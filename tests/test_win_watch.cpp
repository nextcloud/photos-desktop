// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-verify: the Windows folder and device watching of the backup (SPEC §7.17.1, §7.18) on a real Windows:
// ReadDirectoryChangesW (`WatchWindows`) for created, renamed and deleted files, subfolders, ignored names, a buffer
// overflow, a watched folder that goes away and stopping; FolderWatcher on top of it; CM_Register_Notification
// (`WatchWinDevices`) and the DeviceWatcher with a virtual disk that carries a DCIM folder (attached with diskpart, on
// CI runners only); Windows Portable Devices without a device. Skipped on other systems.

#include "backup/DeviceImport.h"
#include "backup/FolderWatcher.h"
#include "backup/MtpBackend.h"
#include "backup/WatchBackend.h"
#include "backup/WatchDevices.h"

#ifdef Q_OS_WIN
#include "backup/WatchWinDevices.h"
#include "backup/WatchWindows.h"

#include <windows.h>
#endif

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp::backup;
using namespace Qt::StringLiterals;

namespace {

[[maybe_unused]] bool touch(const QString &path, const QByteArray &data = "x")
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

/// Changes to the machine itself (a virtual disk) only on CI runners.
[[maybe_unused]] bool onRunner()
{
    return qEnvironmentVariable("GITHUB_ACTIONS") == u"true" || qEnvironmentVariableIntValue("NCP_TEST_CHANGE_SYSTEM") == 1;
}

/// Runs a diskpart script (administrator rights: CI runners have them). Returns its output.
[[maybe_unused]] QString diskpart(const QString &script, const QString &dir, bool *ok)
{
    const QString file = dir + u"/diskpart.txt"_s;
    QFile out(file);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *ok = false;
        return {};
    }
    out.write(script.toLocal8Bit());
    out.close();
    QProcess process;
    process.start(u"diskpart"_s, {u"/s"_s, QDir::toNativeSeparators(file)});
    *ok = process.waitForFinished(120'000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    return QString::fromLocal8Bit(process.readAllStandardOutput() + process.readAllStandardError());
}

} // namespace

class TestWinWatch : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void createRenameDelete();
    void subfolders();
    void ignoredNames();
    void overflow();
    void watchedFolderGoesAway();
    void missingRootAndStop();
    void folderWatcherUsesTheNativeWatcher();
    void deviceNotifications();
    void virtualCardIsFound();
    void portableDevicesWithoutADevice();
};

void TestWinWatch::initTestCase()
{
#ifndef Q_OS_WIN
    QSKIP("Windows only (ReadDirectoryChangesW, CM_Register_Notification, WPD).");
#endif
}

void TestWinWatch::createRenameDelete()
{
#ifdef Q_OS_WIN
    QTemporaryDir root;
    QVERIFY(root.isValid());
    WatchWindows watcher;
    QSignalSpy changed(&watcher, &WatchBackend::changed);
    QSignalSpy overflowed(&watcher, &WatchBackend::overflowed);
    QVERIFY(watcher.watch({root.path()}, {}));
    QCOMPARE(watcher.watchCount(), 1);

    QVERIFY(touch(root.filePath(u"IMG_0001.JPG"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QTest::qWait(200);
    changed.clear();
    QVERIFY(QFile::rename(root.filePath(u"IMG_0001.JPG"_s), root.filePath(u"Holiday.jpg"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QTest::qWait(200);
    changed.clear();
    // A partial download renamed to its final name: the new name counts.
    QVERIFY(touch(root.filePath(u"clip.mp4.part"_s)));
    QTest::qWait(300);
    changed.clear();
    QVERIFY(QFile::rename(root.filePath(u"clip.mp4.part"_s), root.filePath(u"clip.mp4"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QTest::qWait(200);
    changed.clear();
    QVERIFY(QFile::remove(root.filePath(u"Holiday.jpg"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QCOMPARE(overflowed.count(), 0);
#endif
}

void TestWinWatch::subfolders()
{
#ifdef Q_OS_WIN
    QTemporaryDir root;
    QVERIFY(root.isValid());
    WatchWindows watcher;
    QSignalSpy changed(&watcher, &WatchBackend::changed);
    QVERIFY(watcher.watch({root.path()}, {}));
    QVERIFY(QDir(root.path()).mkpath(u"2026/11/Trip"_s));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QTest::qWait(300);
    changed.clear();
    // Three levels down, in a folder made after the watch started: one handle covers the whole tree.
    QVERIFY(touch(root.filePath(u"2026/11/Trip/IMG_0002.HEIC"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QTest::qWait(300);
    changed.clear();
    QVERIFY(QDir(root.filePath(u"2026"_s)).removeRecursively());
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QCOMPARE(watcher.watchCount(), 1);
#endif
}

void TestWinWatch::ignoredNames()
{
#ifdef Q_OS_WIN
    QTemporaryDir root;
    QVERIFY(root.isValid());
    WatchWindows watcher;
    QSignalSpy changed(&watcher, &WatchBackend::changed);
    QVERIFY(watcher.watch({root.path()}, {}));
    // Temporary and system files alone are not worth a pass.
    QVERIFY(touch(root.filePath(u"upload.tmp"_s)));
    QVERIFY(touch(root.filePath(u"~$notes.docx"_s)));
    QVERIFY(touch(root.filePath(u"Thumbs.db"_s)));
    QVERIFY(touch(root.filePath(u"desktop.ini"_s)));
    QVERIFY(touch(root.filePath(u"IMG_0003.JPG.crdownload"_s)));
    QTest::qWait(1500);
    QCOMPARE(changed.count(), 0);
    // Writing into an ignored file is ignored too; a photo next to them is not.
    QVERIFY(touch(root.filePath(u"upload.tmp"_s), "more data"));
    QTest::qWait(500);
    QCOMPARE(changed.count(), 0);
    QVERIFY(touch(root.filePath(u"IMG_0004.JPG"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
#endif
}

void TestWinWatch::overflow()
{
#ifdef Q_OS_WIN
    QTemporaryDir root;
    QVERIFY(root.isValid());
    WatchWindows watcher;
    // A buffer for a handful of events and a reader that pauses: hundreds of files at once overflow it.
    watcher.setBufferSize(1024);
    watcher.setReadDelayForTesting(300);
    QSignalSpy changed(&watcher, &WatchBackend::changed);
    QSignalSpy overflowed(&watcher, &WatchBackend::overflowed);
    QVERIFY(watcher.watch({root.path()}, {}));
    const QString longName = QString(120, u'p');
    for (int i = 0; i < 3000 && overflowed.isEmpty(); ++i) {
        QVERIFY(touch(root.filePath(u"%1-%2.jpg"_s.arg(longName).arg(i))));
        if (i % 500 == 0)
            QCoreApplication::processEvents();
    }
    QTRY_VERIFY_WITH_TIMEOUT(overflowed.count() > 0, 10'000);
    qInfo("overflow reported %d time(s), %d change(s)", int(overflowed.count()), int(changed.count()));
    // Still watching afterwards.
    QTest::qWait(500);
    changed.clear();
    QVERIFY(touch(root.filePath(u"after.jpg"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    QCOMPARE(watcher.watchCount(), 1);
#endif
}

void TestWinWatch::watchedFolderGoesAway()
{
#ifdef Q_OS_WIN
    QTemporaryDir parent;
    QVERIFY(parent.isValid());
    const QString root = parent.filePath(u"Pictures"_s);
    QVERIFY(QDir().mkpath(root + u"/Camera"_s));
    QVERIFY(touch(root + u"/Camera/a.jpg"_s));
    {
        WatchWindows watcher;
        QSignalSpy changed(&watcher, &WatchBackend::changed);
        QSignalSpy overflowed(&watcher, &WatchBackend::overflowed);
        QVERIFY(watcher.watch({root}, {}));
        QTest::qWait(200);
        // The watch handle allows deleting (FILE_SHARE_DELETE): removing the tree works while it is watched.
        QVERIFY(QDir(root).removeRecursively());
        QVERIFY(!QFileInfo::exists(root));
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() + overflowed.count() > 0, 5000);
        // It settles: no stream of signals from a handle whose folder is gone.
        QTest::qWait(1000);
        const auto settled = changed.count() + overflowed.count();
        QTest::qWait(1000);
        QCOMPARE(changed.count() + overflowed.count(), settled);
        qInfo("after removal: %d change(s), %d overflow(s)", int(changed.count()), int(overflowed.count()));
    } // the destructor returns (the thread ended or is stopped)
    // The folder can be made again (no handle keeps it pending deletion).
    QVERIFY(QDir().mkpath(root));
#endif
}

void TestWinWatch::missingRootAndStop()
{
#ifdef Q_OS_WIN
    QTemporaryDir root;
    QVERIFY(root.isValid());
    WatchWindows watcher;
    QSignalSpy changed(&watcher, &WatchBackend::changed);
    // A drive that is not there (unplugged) is left to the periodic passes; the rest is watched.
    QVERIFY(watcher.watch({root.filePath(u"not-there"_s), root.path()}, {}));
    QCOMPARE(watcher.watchCount(), 1);
    watcher.stop();
    QCOMPARE(watcher.watchCount(), 0);
    QVERIFY(touch(root.filePath(u"IMG_0005.JPG"_s)));
    QTest::qWait(800);
    QCOMPARE(changed.count(), 0);
    // Watching again after a stop, and destroying while a read is pending, both work.
    QVERIFY(watcher.watch({root.path()}, {}));
    QVERIFY(touch(root.filePath(u"IMG_0006.JPG"_s)));
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);
    auto *another = new WatchWindows;
    QVERIFY(another->watch({root.path()}, {}));
    QElapsedTimer clock;
    clock.start();
    delete another;
    QVERIFY(clock.elapsed() < 2000);
#endif
}

void TestWinWatch::folderWatcherUsesTheNativeWatcher()
{
#ifdef Q_OS_WIN
    if (qEnvironmentVariable("NCP_WATCH") == u"poll")
        QSKIP("NCP_WATCH=poll is set");
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir(root.path()).mkpath(u"Camera/2026"_s));
    FolderWatcher watcher;
    QSignalSpy changed(&watcher, &FolderWatcher::changed);
    watcher.setRoots({root.path()}, {root.filePath(u"Camera/Excluded"_s)});
    QVERIFY(watcher.isNative());
    QVERIFY(!watcher.isPolling());
    QVERIFY(watcher.watchedFolders().isEmpty()); // no per-folder watches next to the native one
    for (int i = 0; i < 5; ++i)
        QVERIFY(touch(root.filePath(u"Camera/2026/IMG_%1.JPG"_s.arg(i))));
    // Debounced: one signal for the burst, about three seconds later.
    QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 8000);
    QTest::qWait(500);
    QCOMPARE(changed.count(), 1);
#endif
}

void TestWinWatch::deviceNotifications()
{
#ifdef Q_OS_WIN
    WatchWinDevices devices;
    QVERIFY2(devices.isValid(), "CM_Register_Notification refused both interface classes");
    std::unique_ptr<WatchDevices> created(WatchDevices::create(nullptr));
    QVERIFY(created);
    QVERIFY(qobject_cast<WatchWinDevices *>(created.get()));
#endif
}

void TestWinWatch::virtualCardIsFound()
{
#ifdef Q_OS_WIN
    if (!onRunner())
        QSKIP("Attaches a virtual disk with diskpart: CI runners only (or NCP_TEST_CHANGE_SYSTEM=1).");
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString vhd = QDir::toNativeSeparators(dir.filePath(u"card.vhdx"_s));
    bool ok = false;
    // A 64 MB "memory card" with one partition and a drive letter, made once and detached again.
    const DWORD drivesBefore = GetLogicalDrives();
    QString output = diskpart(u"create vdisk file=\"%1\" maximum=64 type=expandable\nselect vdisk file=\"%1\"\nattach vdisk\n"
                              u"convert mbr\ncreate partition primary\nassign\n"_s.arg(vhd),
                              dir.path(), &ok);
    QVERIFY2(ok, qPrintable(output));
    QString letter;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        const DWORD added = GetLogicalDrives() & ~drivesBefore;
        for (int i = 0; i < 26; ++i) {
            if (added & (1u << i))
                letter = QString(QChar(char16_t(u'A' + i))) + u':';
        }
        return !letter.isEmpty();
    }(), 20'000);
    // diskpart's own "format" fails on the runner's virtual disks ("Incorrect function"); format.com does it.
    QProcess format;
    format.start(u"format.com"_s, {letter, u"/FS:NTFS"_s, u"/Q"_s, u"/V:NCPCARD"_s, u"/Y"_s});
    const bool formatted = format.waitForFinished(120'000) && format.exitCode() == 0 && QDir(letter + u"/"_s).exists();
    qInfo("card at %s, formatted: %d %s", qPrintable(letter), formatted,
          formatted ? "" : qPrintable(QString::fromLocal8Bit(format.readAllStandardOutput() + format.readAllStandardError()).simplified()));
    if (formatted) {
        QVERIFY(QDir(letter + u"/"_s).mkpath(u"DCIM/100NCPQT"_s));
        QVERIFY(touch(letter + u"/DCIM/100NCPQT/IMG_0001.JPG"_s));
    }
    output = diskpart(u"select vdisk file=\"%1\"\ndetach vdisk\n"_s.arg(vhd), dir.path(), &ok);
    QVERIFY2(ok, qPrintable(output));
    QTest::qWait(1000);

    // The watcher only polls every ten minutes here: finding the card in time needs the system's notification.
    WatchWinDevices notifications;
    QSignalSpy notified(&notifications, &WatchDevices::changed);
    DeviceWatcher watcher;
    QSignalSpy added(&watcher, &DeviceWatcher::deviceAdded);
    QSignalSpy removed(&watcher, &DeviceWatcher::deviceRemoved);
    watcher.start(600'000);
    QTest::qWait(1500);
    output = diskpart(u"select vdisk file=\"%1\"\nattach vdisk\n"_s.arg(vhd), dir.path(), &ok);
    QVERIFY2(ok, qPrintable(output));
    QTRY_VERIFY_WITH_TIMEOUT(!notified.isEmpty(), 20'000); // CM_Register_Notification: a volume arrived
    qInfo("%d device notification(s) on attach", int(notified.count()));
    if (formatted) {
        QTRY_VERIFY_WITH_TIMEOUT(!added.isEmpty(), 20'000);
        const auto device = added.first().first().value<Device>();
        qInfo("card found at %s (%s)", qPrintable(device.rootPath), qPrintable(device.label));
        QVERIFY(device.dcimPath.endsWith(u"DCIM"_s, Qt::CaseInsensitive));
    }
    notified.clear();
    output = diskpart(u"select vdisk file=\"%1\"\ndetach vdisk\n"_s.arg(vhd), dir.path(), &ok);
    QVERIFY2(ok, qPrintable(output));
    QTRY_VERIFY_WITH_TIMEOUT(!notified.isEmpty(), 20'000); // and went
    if (formatted) {
        QTRY_VERIFY_WITH_TIMEOUT(!removed.isEmpty(), 20'000);
        QCOMPARE(removed.first().first().toString(), added.first().first().value<Device>().id);
    } else {
        QSKIP("The virtual disk could not be formatted here: the device notifications were checked, not the DCIM listing.");
    }
#endif
}

void TestWinWatch::portableDevicesWithoutADevice()
{
#ifdef Q_OS_WIN
    // No phone or camera on a CI runner: WPD answers with an empty list, and a device that is not there fails cleanly.
    auto *backend = MtpBackend::instance();
    QVERIFY(backend);
    QCOMPARE(backend->name(), u"Windows Portable Devices"_s);
    const auto devices = backend->devices();
    qInfo("%d portable device(s)", int(devices.size()));
    MtpDevice missing{u"device:mtp-none"_s, u"Phone"_s, u"Nonexistent phone"_s, u"\\\\?\\usb#vid_0000&pid_0000#0#{6ac27878-a6fa-4155-ba85-f98f491d4f33}"_s};
    QVERIFY(backend->list(missing).empty());
    QTemporaryDir dir;
    QVERIFY(!backend->download(missing, MtpFile{u"DCIM/IMG_0001.JPG"_s, 10, 0, u"o1"_s}, dir.filePath(u"x.jpg"_s)));
    QVERIFY(backend->thumbnail(missing, MtpFile{u"DCIM/IMG_0001.JPG"_s, 10, 0, u"o1"_s}, 256).isNull());
#endif
}

QTEST_MAIN(TestWinWatch)
#include "test_win_watch.moc"
