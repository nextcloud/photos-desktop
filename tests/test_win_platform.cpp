// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-verify: the Windows integration of the platform layer on a real Windows desktop: the screen-reader flag
// (SPI_GETSCREENREADER, set here and read back through the app), Reduce Motion (SPI_GETCLIENTAREAANIMATION), the
// low-memory notification and the working set, the tray icon, Windows Hello where none is set up (it must say "not
// available" and never hang), the session-lock notification, IDesktopWallpaper (a picture set, read back and the old
// one restored), the lock screen without package identity (taken, read back), keeping the display awake and start at
// login. Whatever changes the machine
// (screen reader, animations, wallpaper, lock screen) runs on CI runners only. Skipped on other systems.

#include "core/AppModel.h"
#include "core/BackupModel.h"
#include "media/CacheMemoryPressure.h"
#include "platform/AmbientDesktop.h"
#include "platform/Autostart.h"
#include "platform/PlatformAuth.h"
#include "platform/Tray.h"
#include "ui/FilmController.h"
#include "ui/PerfProbe.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QSettings>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTemporaryDir>
#include <QTest>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>

#include <shobjidl.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.System.UserProfile.h>
#include <wtsapi32.h>
#endif

using namespace ncp;
using namespace Qt::StringLiterals;

namespace {

[[maybe_unused]] bool onRunner()
{
    return qEnvironmentVariable("GITHUB_ACTIONS") == u"true" || qEnvironmentVariableIntValue("NCP_TEST_CHANGE_SYSTEM") == 1;
}

#ifdef Q_OS_WIN
/// The first monitor's desktop picture and position, as Explorer reports them.
QString currentWallpaper(DESKTOP_WALLPAPER_POSITION *position = nullptr)
{
    QString result;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IDesktopWallpaper *wallpaper = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&wallpaper)))) {
        LPWSTR monitor = nullptr;
        if (SUCCEEDED(wallpaper->GetMonitorDevicePathAt(0, &monitor))) {
            LPWSTR path = nullptr;
            if (SUCCEEDED(wallpaper->GetWallpaper(monitor, &path))) {
                result = QString::fromWCharArray(path);
                CoTaskMemFree(path);
            }
            CoTaskMemFree(monitor);
        }
        if (position)
            wallpaper->GetPosition(position);
        wallpaper->Release();
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    return result;
}

/// The lock screen's picture as Windows reports it.
QString lockScreenImage()
{
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
    }
    try {
        const auto uri = winrt::Windows::System::UserProfile::LockScreen::OriginalImageFile();
        return uri ? QString::fromWCharArray(uri.AbsoluteUri().c_str()) : QString();
    } catch (const winrt::hresult_error &error) {
        return u"error: "_s + QString::fromWCharArray(error.message().c_str());
    }
}

void restoreWallpaper(const QString &file)
{
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IDesktopWallpaper *wallpaper = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&wallpaper)))) {
        const std::wstring path = file.toStdWString();
        wallpaper->SetWallpaper(nullptr, path.c_str());
        wallpaper->Release();
    }
    if (SUCCEEDED(init))
        CoUninitialize();
}
#endif

} // namespace

class TestWinPlatform : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void screenReaderFlag();
    void reduceMotion();
    void memoryPressureSource();
    void workingSet();
    void trayIcon();
    void windowsHelloNotAvailable();
    void screenLockNotification();
    void desktopWallpaper();
    void lockScreenWithoutPackage();
    void displayStaysAwake();
    void startAtLogin();

private:
    QTemporaryDir m_dir;
};

void TestWinPlatform::initTestCase()
{
#ifndef Q_OS_WIN
    QSKIP("Windows only (SystemParametersInfo, the notification area, Windows Hello, IDesktopWallpaper, the registry).");
#else
    QStandardPaths::setTestModeEnabled(true);
    qunsetenv("NCP_SCREEN_READER");
    qunsetenv("NCP_REDUCE_MOTION");
    qunsetenv("NCP_WALLPAPER_DRY_RUN");
    qunsetenv("NCP_APPLOCK_NO_SYSTEM");
    QVERIFY(m_dir.isValid());
    qInfo("platform plugin: %s", qPrintable(QGuiApplication::platformName()));
#endif
}

void TestWinPlatform::screenReaderFlag()
{
#ifdef Q_OS_WIN
    BOOL before = FALSE;
    QVERIFY(SystemParametersInfoW(SPI_GETSCREENREADER, 0, &before, 0));
    QCOMPARE(ui::FilmController::screenReaderActive(), bool(before));
    if (!onRunner())
        QSKIP("Setting the system's screen-reader flag: CI runners only (or NCP_TEST_CHANGE_SYSTEM=1).");
    // What Narrator, NVDA and JAWS do when they start, and when they quit.
    QVERIFY(SystemParametersInfoW(SPI_SETSCREENREADER, TRUE, nullptr, SPIF_SENDCHANGE));
    const bool on = ui::FilmController::screenReaderActive();
    QVERIFY(SystemParametersInfoW(SPI_SETSCREENREADER, FALSE, nullptr, SPIF_SENDCHANGE));
    const bool off = ui::FilmController::screenReaderActive();
    SystemParametersInfoW(SPI_SETSCREENREADER, before, nullptr, SPIF_SENDCHANGE);
    QVERIFY(on);
    QVERIFY(!off);
    // The override for tests still wins.
    qputenv("NCP_SCREEN_READER", "1");
    QVERIFY(ui::FilmController::screenReaderActive());
    qunsetenv("NCP_SCREEN_READER");
#endif
}

void TestWinPlatform::reduceMotion()
{
#ifdef Q_OS_WIN
    if (!onRunner())
        QSKIP("Turning the system's animations off: CI runners only (or NCP_TEST_CHANGE_SYSTEM=1).");
    BOOL before = TRUE;
    QVERIFY(SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &before, 0));
    // Settings › Accessibility › Visual effects › Animation effects off (read once, so set before the first read).
    QVERIFY(SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, reinterpret_cast<PVOID>(FALSE), SPIF_SENDCHANGE));
    const bool reduced = platform::AmbientDesktop::reduceMotion();
    SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, reinterpret_cast<PVOID>(quintptr(before)), SPIF_SENDCHANGE);
    QVERIFY(reduced);
#endif
}

void TestWinPlatform::memoryPressureSource()
{
#ifdef Q_OS_WIN
    auto *monitor = media::CacheMemoryPressure::instance();
    // CreateMemoryResourceNotification(LowMemoryResourceNotification) is open; a runner with 16 GB is not short.
    QVERIFY(monitor->hasSystemSource());
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    GlobalMemoryStatusEx(&status);
    qInfo("memory: %llu MB available of %llu MB, level %d", status.ullAvailPhys >> 20, status.ullTotalPhys >> 20,
          monitor->currentLevel());
    if (status.ullAvailPhys > 1024ull * 1024 * 1024)
        QCOMPARE(monitor->currentLevel(), -1);
#endif
}

void TestWinPlatform::workingSet()
{
#ifdef Q_OS_WIN
    const double before = ui::PerfProbe::residentBytes();
    QVERIFY2(before > 4 * 1024 * 1024, qPrintable(QString::number(before)));
    // 256 MB touched page by page: the working set grows by about that much.
    constexpr size_t size = 256u * 1024 * 1024;
    std::vector<char> block(size);
    for (size_t i = 0; i < size; i += 4096)
        block[i] = char(1 + (i / 4096) % 100);
    const double after = ui::PerfProbe::residentBytes();
    qInfo("working set %.0f MB, %.0f MB after touching 256 MB", before / 1048576, after / 1048576);
    QVERIFY(after - before > 200.0 * 1024 * 1024);
    QVERIFY(block[4096] == char(2));
#endif
}

void TestWinPlatform::trayIcon()
{
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() != u"windows")
        QSKIP("Needs the Windows platform plugin (QT_QPA_PLATFORM=windows).");
    QVERIFY(QSystemTrayIcon::isSystemTrayAvailable());
    core::AppModel app;
    core::BackupModel backup(&app);
    int opened = 0;
    platform::Tray tray(&backup, [&opened] { ++opened; });
    QVERIFY(tray.isAvailable());
    // Without backup, wallpaper shuffle or a device, the app keeps no icon in the notification area…
    QVERIFY(!tray.isVisible());
    // …with the shuffle on it does.
    int next = 0;
    tray.setWallpaperShuffle(true, [&next] { ++next; });
    QVERIFY(tray.isVisible());
    const QStringList entries = tray.menuEntries();
    qInfo("tray menu: %s", qPrintable(entries.join(u" | "_s)));
    QVERIFY(entries.contains(u"Open Nextcloud Photos"_s));
    QVERIFY(entries.contains(u"Next Wallpaper"_s));
    QVERIFY(entries.contains(u"Quit Nextcloud Photos"_s));
    // The shell has the icon: it reports where it is.
    QSystemTrayIcon *icon = tray.findChild<QSystemTrayIcon *>();
    QVERIFY(icon);
    QTRY_VERIFY_WITH_TIMEOUT(icon->geometry().isValid() && !icon->geometry().isEmpty(), 5000);
    qInfo("icon at %d,%d %dx%d", icon->geometry().x(), icon->geometry().y(), icon->geometry().width(), icon->geometry().height());
    QVERIFY(QSystemTrayIcon::supportsMessages());
    QVERIFY(tray.notify(u"Nextcloud Photos"_s, u"A test notification from win-verify"_s));
    tray.setRestricted(true);
    QCOMPARE(tray.menuEntries().filter(u"Wallpaper"_s).size(), 0);
    tray.setWallpaperShuffle(false, {});
    QVERIFY(!tray.isVisible());
#endif
}

void TestWinPlatform::windowsHelloNotAvailable()
{
#ifdef Q_OS_WIN
    QCOMPARE(platform::systemAuthenticationName(), u"Windows Hello"_s);
    QObject context;
    std::optional<bool> available;
    QElapsedTimer clock;
    clock.start();
    platform::checkSystemAuthentication(&context, [&available](bool value) { available = value; });
    QTRY_VERIFY_WITH_TIMEOUT(available.has_value(), 20'000);
    qInfo("Windows Hello available: %s (answered in %lld ms)", *available ? "yes" : "no", clock.elapsed());
    if (!onRunner())
        return; // a developer's PC may have Hello
    QVERIFY(!*available); // no camera, fingerprint reader or PIN on a runner: the app keeps its own PIN
    // Asking anyway (the app does not, but must not hang if it did): an answer, not granted.
    std::optional<std::pair<bool, QString>> answer;
    clock.restart();
    platform::authenticate(u"test the app lock"_s, &context, [&answer](bool granted, const QString &message) {
        answer = std::make_pair(granted, message);
    });
    QTRY_VERIFY_WITH_TIMEOUT(answer.has_value(), 30'000);
    qInfo("authenticate: granted %d, \"%s\" after %lld ms", answer->first, qPrintable(answer->second), clock.elapsed());
    QVERIFY(!answer->first);
#endif
}

void TestWinPlatform::screenLockNotification()
{
#ifdef Q_OS_WIN
    QObject context;
    int locked = 0;
    QVERIFY2(platform::watchScreenLock(&context, [&locked] { ++locked; }), "WTSRegisterSessionNotification failed");
    // What Windows sends on Win+L (a real lock would end the runner's desktop session for the other tests).
    const HWND window = FindWindowExW(HWND_MESSAGE, nullptr, L"NextcloudPhotosScreenLock", nullptr);
    QVERIFY(window);
    SendMessageW(window, WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK, 0);
    QTest::qWait(100);
    QCOMPARE(locked, 0);
    SendMessageW(window, WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK, 0);
    QTRY_COMPARE(locked, 1);
#endif
}

void TestWinPlatform::desktopWallpaper()
{
#ifdef Q_OS_WIN
    const auto support = platform::AmbientDesktop::support();
    QVERIFY(support.desktop);
    if (!onRunner())
        QSKIP("Changes the desktop picture: CI runners only (or NCP_TEST_CHANGE_SYSTEM=1).");
    const QString before = currentWallpaper();
    qInfo("desktop picture before: \"%s\"", qPrintable(before));
    const QString file = QDir::toNativeSeparators(m_dir.filePath(u"wallpaper.jpg"_s));
    QImage picture(1280, 720, QImage::Format_RGB32);
    picture.fill(QColor(0, 130, 201));
    QVERIFY(picture.save(file, "JPG"));
    QObject context;
    std::optional<std::pair<bool, QString>> result;
    platform::AmbientDesktop::setPicture(file, platform::AmbientDesktop::Desktop, &context,
                                         [&result](bool ok, const QString &message) { result = std::make_pair(ok, message); });
    QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 30'000);
    QVERIFY2(result->first, qPrintable(result->second));
    // Explorer applies it a moment later.
    const QString wanted = QDir::fromNativeSeparators(file).toLower();
    DESKTOP_WALLPAPER_POSITION position = DWPOS_CENTER;
    QString after;
    for (int i = 0; i < 50 && QDir::fromNativeSeparators(after).toLower() != wanted; ++i) {
        QTest::qWait(100);
        after = currentWallpaper(&position);
    }
    wchar_t spi[MAX_PATH] = {};
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, spi, 0);
    restoreWallpaper(before);
    qInfo("desktop picture set: \"%s\", position %d; SPI_GETDESKWALLPAPER \"%s\"", qPrintable(after), int(position),
          qPrintable(QString::fromWCharArray(spi)));
    QCOMPARE(QDir::fromNativeSeparators(after).toLower(), QDir::fromNativeSeparators(file).toLower());
    QCOMPARE(int(position), int(DWPOS_FILL));
    QTRY_COMPARE_WITH_TIMEOUT(currentWallpaper().toLower(), before.toLower(), 5000); // restored
#endif
}

void TestWinPlatform::lockScreenWithoutPackage()
{
#ifdef Q_OS_WIN
    // The test runs without package identity, like the MSI build: Windows takes the picture anyway (checked on
    // Windows Server 2022), so the lock screen is offered to every installation.
    const auto support = platform::AmbientDesktop::support();
    QVERIFY(support.lockScreen);
    if (!onRunner())
        QSKIP("Tries to change the lock screen: CI runners only (or NCP_TEST_CHANGE_SYSTEM=1).");
    const QString before = lockScreenImage();
    const QString file = QDir::toNativeSeparators(m_dir.filePath(u"lockscreen.jpg"_s));
    QImage picture(1280, 720, QImage::Format_RGB32);
    picture.fill(QColor(200, 80, 20));
    QVERIFY(picture.save(file, "JPG"));
    QObject context;
    std::optional<std::pair<bool, QString>> result;
    QElapsedTimer clock;
    clock.start();
    platform::AmbientDesktop::setPicture(file, platform::AmbientDesktop::LockScreen, &context,
                                         [&result](bool ok, const QString &message) { result = std::make_pair(ok, message); });
    QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 30'000);
    const QString after = lockScreenImage();
    qInfo("lock screen: ok %d, \"%s\" after %lld ms; image before \"%s\", after \"%s\"", result->first,
          qPrintable(result->second), clock.elapsed(), qPrintable(before), qPrintable(after));
    QVERIFY2(result->first, qPrintable(result->second));
    QVERIFY2(after.endsWith(QDir::fromNativeSeparators(file).section(u'/', -2), Qt::CaseInsensitive), qPrintable(after));
#endif
}

void TestWinPlatform::displayStaysAwake()
{
#ifdef Q_OS_WIN
    platform::FrameAwake awake(u"photo frame"_s);
    QVERIFY(awake.isHeld());
#endif
}

void TestWinPlatform::startAtLogin()
{
#ifdef Q_OS_WIN
    // A profile of its own: the real entry (if any) is not touched.
    qputenv("NCP_PROFILE", "win-verify-test");
    const QString key = u"HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"_s;
    QVERIFY(platform::Autostart::setEnabled(true));
    QVERIFY(platform::Autostart::isEnabled());
    const QString command = QSettings(key, QSettings::NativeFormat).value(u"NextcloudPhotos-win-verify-test"_s).toString();
    qInfo("Run entry: %s", qPrintable(command));
    QCOMPARE(command, platform::Autostart::command());
    QVERIFY(command.contains(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()), Qt::CaseInsensitive));
    QVERIFY(command.endsWith(u"--minimized"_s));
    QVERIFY(platform::Autostart::setEnabled(false));
    QVERIFY(!platform::Autostart::isEnabled());
    QVERIFY(!QSettings(key, QSettings::NativeFormat).contains(u"NextcloudPhotos-win-verify-test"_s));
    qunsetenv("NCP_PROFILE");
#endif
}

QTEST_MAIN(TestWinPlatform)
#include "test_win_platform.moc"
