// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: what the importance-aware cache keeps per account (Apple §18.2.1–18.2.2), migration 10.

#include "store/AccountStore.h"
#include "store/CacheImportanceStore.h"
#include "domain/CacheImportance.h"

#include "ThreadCpuTimer.h"

#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace ncp;
using namespace ncp::store;

namespace {
QDateTime day(int y, int m, int d)
{
    return QDateTime(QDate(y, m, d), QTime(12, 0), QTimeZone::UTC);
}

MediaItem photo(qint64 id, const QDateTime &date, bool favorite = false)
{
    MediaItem item;
    item.fileId = id;
    item.path = u"/Photos/%1.jpg"_s.arg(id);
    item.name = u"%1.jpg"_s.arg(id);
    item.mimeType = u"image/jpeg"_s;
    item.capturedAt = double(date.toSecsSinceEpoch());
    item.modifiedAt = *item.capturedAt;
    item.isFavorite = favorite;
    return item;
}
} // namespace

class TestCacheStore : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

private Q_SLOTS:
    void viewsAreCountedAndBounded()
    {
        AccountStore store(m_dir.filePath(u"views.sqlite"_s));
        store.migrate();
        CacheImportanceStore cache(store.db());
        cache.noteViewed(1, day(2026, 11, 1));
        cache.noteViewed(1, day(2026, 11, 2));
        store.noteViewed(1); // the viewer's path through AccountStore counts too
        QCOMPARE(cache.viewCount(1), 3);
        for (int i = 0; i < CacheImportanceStore::viewedBound + 5; ++i)
            cache.noteViewed(100 + i, day(2026, 1, 1).addSecs(i));
        QCOMPARE(store.db().scalar(u"SELECT count(*) FROM recentlyViewed"_s)->toInt(), CacheImportanceStore::viewedBound);
        // The oldest went.
        QCOMPARE(cache.viewCount(100), 0);
        QCOMPARE(cache.viewCount(1), 3);
    }

    void rolesAreRewrittenOnlyForTheirBit()
    {
        AccountStore store(m_dir.filePath(u"roles.sqlite"_s));
        store.migrate();
        CacheImportanceStore cache(store.db());
        cache.setRole(4, {3, 1, 2});
        cache.setRole(2, {2, 5});
        QCOMPARE(cache.filesWithRole(4), (QList<FileId>{1, 2, 3}));
        cache.setRole(4, {7});
        QCOMPARE(cache.filesWithRole(4), (QList<FileId>{7}));
        QCOMPARE(cache.filesWithRole(2), (QList<FileId>{2, 5}));
        QCOMPARE(store.db().scalar(u"SELECT count(*) FROM cacheRole"_s)->toInt(), 3);
    }

    void tiersComeFromEveryReason()
    {
        AccountStore store(m_dir.filePath(u"tiers.sqlite"_s));
        store.migrate();
        const QDateTime now = day(2026, 11, 24);
        store.upsert({photo(1, day(2015, 6, 1)), photo(2, now.addDays(-1)), photo(3, day(2015, 6, 1), true),
                      photo(4, day(2015, 6, 1)), photo(5, day(2015, 6, 1)), photo(6, day(2019, 11, 25))});
        CacheImportanceStore cache(store.db());
        cache.noteViewed(4, now.addDays(-1));
        cache.setRole(ncp::domain::CacheImportance::MemoryCover, {5});
        const auto tiers = cache.tiers(now);
        QVERIFY(!tiers.contains(1));      // nothing
        QCOMPARE(tiers.value(2), quint8(4)); // recent: 0.89
        QCOMPARE(tiers.value(3), quint8(2)); // old favourite: 0.35
        QCOMPARE(tiers.value(4), quint8(3)); // viewed yesterday: 0.67
        QCOMPARE(tiers.value(5), quint8(3)); // memory cover: 0.65
        QCOMPARE(tiers.value(6), quint8(4)); // on this day tomorrow: 0.99
    }

    void aHundredThousandPhotosAreRankedQuickly()
    {
        AccountStore store(m_dir.filePath(u"big.sqlite"_s));
        store.migrate();
        std::vector<MediaItem> items;
        items.reserve(100'000);
        const QDateTime now = day(2026, 11, 24);
        for (int i = 0; i < 100'000; ++i)
            items.push_back(photo(i + 1, now.addSecs(-qint64(i) * 3600), i % 50 == 0));
        store.upsert(items);
        CacheImportanceStore cache(store.db());
        ThreadCpuTimer timer;
        timer.start();
        const auto tiers = cache.tiers(now);
        qInfo("tiers of 100 000 photos in %lld ms (%lld with a reason)", timer.elapsed(), qint64(tiers.size()));
        QVERIFY(timer.elapsed() < 3000);
        QVERIFY(tiers.size() > 8000);
    }
};

QTEST_GUILESS_MAIN(TestCacheStore)
#include "test_cache_store.moc"
