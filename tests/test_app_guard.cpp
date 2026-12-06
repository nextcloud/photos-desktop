// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The last-resort guard (app/GuardedApplication.h): an exception that escapes a slot or an event handler, on the GUI
// thread or on a worker thread with an event loop, is logged and the app goes on. Without the guard the first of
// these tests ends the process in std::terminate.

#include "app/GuardedApplication.h"
#include "store/Sqlite.h"

#include <QSemaphore>
#include <QStringList>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <stdexcept>

using namespace Qt::StringLiterals;

namespace {

QStringList criticals;
QtMessageHandler previousHandler = nullptr;

void capture(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type == QtCriticalMsg && QByteArray(context.category) == "ncp.app")
        criticals.append(message);
    else if (previousHandler)
        previousHandler(type, context, message);
}

} // namespace

class TestAppGuard : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void init()
    {
        criticals.clear();
        previousHandler = qInstallMessageHandler(capture);
    }
    void cleanup() { qInstallMessageHandler(previousHandler); }

    void anExceptionFromASlotIsLoggedAndTheAppGoesOn()
    {
        bool after = false;
        QTimer::singleShot(0, this, [] { throw ncp::store::SqlError(13, u"database or disk is full"_s); });
        QTimer::singleShot(10, this, [&] { after = true; });
        QTRY_VERIFY(after); // the event loop is still running
        QCOMPARE(criticals.size(), 1);
        QVERIFY2(criticals.first().contains(u"database or disk is full"_s), qPrintable(criticals.first()));
    }

    void anExceptionOnAWorkerThreadIsLoggedAndTheThreadGoesOn()
    {
        // The sync engine, the outbox and the upload worker live on QThreads with an event loop: their events go
        // through the application's notify() too.
        QThread thread;
        QObject worker;
        worker.moveToThread(&thread);
        thread.start();
        QSemaphore done;
        QMetaObject::invokeMethod(&worker, [] { throw std::runtime_error("thrown on the worker"); });
        QMetaObject::invokeMethod(&worker, [&] { done.release(); });
        QVERIFY(done.tryAcquire(1, 10'000)); // the thread's loop survived and ran the next call
        thread.quit();
        QVERIFY(thread.wait(10'000));
        QCOMPARE(criticals.size(), 1);
        QVERIFY(criticals.first().contains(u"thrown on the worker"_s));
    }

    void somethingThatIsNoStdExceptionIsCaughtToo()
    {
        bool after = false;
        QTimer::singleShot(0, this, [] { throw 42; });
        QTimer::singleShot(10, this, [&] { after = true; });
        QTRY_VERIFY(after);
        QCOMPARE(criticals.size(), 1);
    }
};

int main(int argc, char **argv)
{
    ncp::app::GuardedApplication<QCoreApplication> app(argc, argv);
    TestAppGuard test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_app_guard.moc"
