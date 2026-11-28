// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "store/OutboxScheduler.h"

#include <QTest>

using namespace ncp::store;
using Entry = OutboxScheduler::Entry;

class TestOutbox : public QObject
{
    Q_OBJECT

    static Entry file(qint64 id, ncp::FileId fileId, bool due = true)
    {
        Entry e;
        e.id = id;
        e.fileId = fileId;
        e.due = due;
        return e;
    }
    static Entry album(qint64 id, const QString &albumId, bool structural, ncp::FileId fileId = 0)
    {
        Entry e;
        e.id = id;
        e.fileId = fileId;
        e.albums = {albumId};
        e.albumStructural = structural;
        return e;
    }

private Q_SLOTS:
    void upToFiveAtOnce()
    {
        QList<Entry> pending;
        for (int i = 1; i <= 8; ++i)
            pending.append(file(i, 100 + i));
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{1, 2, 3, 4, 5}));
        // Two in flight leave room for three more.
        QCOMPARE(OutboxScheduler::pick(pending, {1, 2}), (QList<qint64>{3, 4, 5}));
        QVERIFY(OutboxScheduler::pick(pending, {1, 2, 3, 4, 5}).isEmpty());
    }

    void neverTwoForOneFile()
    {
        // Favourite then delete of file 7: the delete waits, other files go ahead.
        const QList<Entry> pending{file(1, 7), file(2, 7), file(3, 8), file(4, 7), file(5, 9)};
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{1, 3, 5}));
        // While 1 is in flight nothing else for file 7 starts.
        QCOMPARE(OutboxScheduler::pick(pending, {1}), (QList<qint64>{3, 5}));
        // When 1 is done (gone from the queue) 2 is next for the file, still before 4.
        const QList<Entry> after{file(2, 7), file(3, 8), file(4, 7), file(5, 9)};
        QCOMPARE(OutboxScheduler::pick(after, {3}), (QList<qint64>{2, 5}));
    }

    void backingOffFileHoldsBackItsLaterOperations()
    {
        // Operation 1 got a 423 and is not due yet: 2 (same file) must not overtake it; file 9 is not held back.
        const QList<Entry> pending{file(1, 7, false), file(2, 7), file(3, 9)};
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{3}));
    }

    void albumOrder()
    {
        // Create the album, then add three files: the adds wait for the creation, then go in parallel.
        const QList<Entry> pending{album(1, "own:Trip", true), album(2, "own:Trip", false, 11), album(3, "own:Trip", false, 12),
                                   album(4, "own:Trip", false, 13), file(5, 20)};
        QCOMPARE(OutboxScheduler::pick(pending, {}), (QList<qint64>{1, 5}));
        const QList<Entry> created{album(2, "own:Trip", false, 11), album(3, "own:Trip", false, 12),
                                   album(4, "own:Trip", false, 13), album(6, "own:Trip", true)};
        // A later rename/delete waits for the adds queued before it.
        QCOMPARE(OutboxScheduler::pick(created, {}), (QList<qint64>{2, 3, 4}));
        // Other albums are independent.
        const QList<Entry> two{album(1, "own:A", true), album(2, "own:B", false, 5)};
        QCOMPARE(OutboxScheduler::pick(two, {}), (QList<qint64>{1, 2}));
        // A rename touches the old and the new name.
        Entry rename = album(1, "own:A", true);
        rename.albums.append("own:B");
        const QList<Entry> renamed{rename, album(2, "own:B", false, 5)};
        QCOMPARE(OutboxScheduler::pick(renamed, {}), (QList<qint64>{1}));
    }
};

QTEST_GUILESS_MAIN(TestOutbox)
#include "test_outbox.moc"
