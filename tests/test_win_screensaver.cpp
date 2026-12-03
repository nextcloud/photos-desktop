// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-verify: the Windows screen saver `NextcloudPhotos.scr` (SPEC-2026-11-27 §8.8) as Windows starts it: `/s` full
// screen on every display with the album's previews from an account database and preview cache made here (and nothing
// while the app lock is on), ending on mouse input; `/p <hwnd>` as a child of a window of this test that ends when the
// window goes; `/c` with and without an album to choose from, and while the app lock is on. The saver runs with its own
// profile (NCP_PROFILE) and reports what it shows through NCP_SCREENSAVER_REPORT. Windows only; input is sent on CI
// runners only.

#include "media/ImagePipeline.h"
#include "store/AccountStore.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace ncp;
using namespace Qt::StringLiterals;

namespace {

const QString profile = u"win-verify-test"_s;

[[maybe_unused]] bool onRunner()
{
    return qEnvironmentVariable("GITHUB_ACTIONS") == u"true" || qEnvironmentVariableIntValue("NCP_TEST_CHANGE_SYSTEM") == 1;
}

/// The saver's settings: the app's (`nextcloud.com` / `nextcloud-photos`) with the test's profile.
[[maybe_unused]] std::unique_ptr<QSettings> saverSettings()
{
    return std::make_unique<QSettings>(u"nextcloud.com"_s, u"nextcloud-photos-"_s + profile);
}

[[maybe_unused]] QJsonObject readReport(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

#ifdef Q_OS_WIN
struct ProcessWindows
{
    DWORD pid = 0;
    QList<HWND> windows;
};

/// Visible top-level windows of a process.
QList<HWND> windowsOf(qint64 pid)
{
    ProcessWindows found{DWORD(pid), {}};
    EnumWindows(
        [](HWND hwnd, LPARAM data) -> BOOL {
            auto *found = reinterpret_cast<ProcessWindows *>(data);
            DWORD owner = 0;
            GetWindowThreadProcessId(hwnd, &owner);
            if (owner == found->pid && IsWindowVisible(hwnd))
                found->windows.append(hwnd);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&found));
    return found.windows;
}

QString titleOf(HWND hwnd)
{
    wchar_t text[256] = {};
    GetWindowTextW(hwnd, text, 255);
    return QString::fromWCharArray(text);
}

/// A plain Win32 window as the preview area of Windows' screen saver settings.
HWND createHostWindow(int width, int height)
{
    static const wchar_t *className = L"NcpScreensaverTestHost";
    static bool registered = false;
    if (!registered) {
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = DefWindowProcW;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = className;
        windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        RegisterClassW(&windowClass);
        registered = true;
    }
    RECT rect{0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    return CreateWindowExW(0, className, L"Screen saver preview", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40,
                           rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

QColor screenPixel(QPoint point)
{
    HDC screen = GetDC(nullptr);
    const COLORREF color = GetPixel(screen, point.x(), point.y());
    ReleaseDC(nullptr, screen);
    return QColor(GetRValue(color), GetGValue(color), GetBValue(color));
}

void moveMouse(int dx, int dy)
{
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = dx;
    input.mi.dy = dy;
    input.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &input, sizeof(input));
}
#endif

} // namespace

class TestWinScreensaver : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void fullScreenShowsTheAlbum();
    void fullScreenEndsOnMouseInput();
    void appLockShowsNothing();
    void previewInAHostWindow();
    void previewWithColonArgument();
    void previewWithoutAWindow();
    void settingsDialog();
    void settingsWithoutAnAlbum();
    void settingsWhileLocked();
    void cleanupTestCase();

private:
    QProcessEnvironment environment(const QString &report = {}) const;
    bool start(QProcess &process, const QStringList &arguments, const QString &report = {});

    QTemporaryDir m_dir;
    QString m_saver;
    QString m_albumId;
};

void TestWinScreensaver::initTestCase()
{
#if !defined(Q_OS_WIN) || !defined(NCP_SCREENSAVER_PATH)
    QSKIP("Windows only (the screen saver is built for Windows).");
#else
    m_saver = QStringLiteral(NCP_SCREENSAVER_PATH);
    QVERIFY2(QFileInfo::exists(m_saver), qPrintable(m_saver));
    QVERIFY(m_dir.isValid());
    // An account database with an album of two photos and their previews in the cache, as the app leaves them.
    const QString database = m_dir.filePath(u"account.sqlite"_s);
    const QString cache = m_dir.filePath(u"cache"_s);
    try {
        store::AccountStore account(database);
        account.migrate();
        std::vector<MediaItem> items;
        std::vector<store::AccountStore::AlbumChild> children;
        for (FileId id : {FileId(101), FileId(102)}) {
            MediaItem item;
            item.fileId = id;
            item.path = u"/Photos/IMG_%1.JPG"_s.arg(id);
            item.name = item.path.section(u'/', -1);
            item.mimeType = u"image/jpeg"_s;
            item.kind = MediaKind::Image;
            item.etag = u"etag%1"_s.arg(id);
            item.capturedAt = 1'790'000'000 + double(id);
            item.modifiedAt = 1'790'000'000 + double(id);
            items.push_back(item);
            children.push_back({item, u"%1-IMG.JPG"_s.arg(id), u"user"_s, item.path});
            media::ImageKey key;
            key.fileId = id;
            key.etag = item.etag;
            key.bucket = 1024;
            const QString preview = media::CachePaths::preview(cache, key);
            QVERIFY(QDir().mkpath(QFileInfo(preview).absolutePath()));
            QImage red(1024, 768, QImage::Format_RGB32);
            red.fill(QColor(230, 20, 20));
            QVERIFY(red.save(preview, "JPG"));
        }
        account.upsert(items);
        Album album;
        album.name = u"Screen saver"_s;
        album.title = u"Screen saver"_s;
        album.itemCount = 2;
        account.replaceAlbums(AlbumKind::Own, {album});
        m_albumId = album.id();
        account.replaceAlbumContent(m_albumId, children);
    } catch (const std::exception &error) {
        QFAIL(error.what());
    }
    const auto settings = saverSettings();
    settings->remove(QString());
    settings->setValue(u"screensaver/albumId"_s, m_albumId);
    settings->setValue(u"screensaver/title"_s, u"Screen saver"_s);
    settings->setValue(u"screensaver/database"_s, database);
    settings->setValue(u"screensaver/cache"_s, cache);
    settings->sync();
#endif
}

QProcessEnvironment TestWinScreensaver::environment(const QString &report) const
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(u"NCP_PROFILE"_s, profile);
    env.insert(u"QT_QPA_PLATFORM"_s, u"windows"_s);
    if (!report.isEmpty()) {
        env.insert(u"NCP_SCREENSAVER_REPORT"_s, report);
        env.insert(u"NCP_SCREENSAVER_REPORT_MS"_s, u"3500"_s);
    }
    return env;
}

bool TestWinScreensaver::start(QProcess &process, const QStringList &arguments, const QString &report)
{
    QFile::remove(report);
    process.setProcessEnvironment(environment(report));
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(m_saver, arguments);
    return process.waitForStarted(10'000);
}

void TestWinScreensaver::fullScreenShowsTheAlbum()
{
#ifdef Q_OS_WIN
    const QString report = m_dir.filePath(u"report-s.json"_s);
    QProcess saver;
    QVERIFY(start(saver, {u"/s"_s}, report));
    // On screen: the photos (red) cover the middle of the main display.
    QTest::qWait(2500);
    const QRect primary(0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    const QColor middle = screenPixel(primary.center());
    qInfo("screen %dx%d, middle pixel %s", primary.width(), primary.height(), qPrintable(middle.name()));
    QVERIFY(!windowsOf(saver.processId()).isEmpty());
    QVERIFY(saver.waitForFinished(15'000));
    QCOMPARE(saver.exitStatus(), QProcess::NormalExit);
    QCOMPARE(saver.exitCode(), 0);
    const QJsonObject state = readReport(report);
    qInfo("%s", QJsonDocument(state).toJson(QJsonDocument::Compact).constData());
    QCOMPARE(state.value(u"files"_s).toInt(), 2);
    QVERIFY(state.value(u"screens"_s).toInt() >= 1);
    QCOMPARE(state.value(u"views"_s).toInt(), state.value(u"screens"_s).toInt());
    QCOMPARE(state.value(u"pictures"_s).toInt(), state.value(u"views"_s).toInt());
    QVERIFY(state.value(u"fullScreen"_s).toBool());
    QVERIFY2(middle.red() > 180 && middle.green() < 80 && middle.blue() < 80, qPrintable(middle.name()));
#endif
}

void TestWinScreensaver::fullScreenEndsOnMouseInput()
{
#ifdef Q_OS_WIN
    if (!onRunner())
        QSKIP("Moves the mouse: CI runners only (or NCP_TEST_CHANGE_SYSTEM=1).");
    QProcess saver;
    QVERIFY(start(saver, {u"/S"_s}));
    QTRY_VERIFY_WITH_TIMEOUT(!windowsOf(saver.processId()).isEmpty(), 10'000);
    QTest::qWait(1500);
    QVERIFY(saver.state() == QProcess::Running); // it does not end by itself
    QElapsedTimer clock;
    clock.start();
    for (int i = 0; i < 10 && !saver.waitForFinished(500); ++i)
        moveMouse(i % 2 ? -40 : 40, 25);
    if (saver.state() != QProcess::NotRunning) {
        saver.kill();
        saver.waitForFinished();
        QFAIL("the screen saver did not end on mouse movement");
    }
    qInfo("ended %lld ms after the mouse moved", clock.elapsed());
    QCOMPARE(saver.exitCode(), 0);
#endif
}

void TestWinScreensaver::appLockShowsNothing()
{
#ifdef Q_OS_WIN
    saverSettings()->setValue(u"appLock/enabled"_s, true);
    const QString report = m_dir.filePath(u"report-locked.json"_s);
    QProcess saver;
    QVERIFY(start(saver, {u"/s"_s}, report));
    QVERIFY(saver.waitForFinished(15'000));
    saverSettings()->remove(u"appLock"_s);
    const QJsonObject state = readReport(report);
    QVERIFY(state.value(u"locked"_s).toBool());
    QCOMPARE(state.value(u"files"_s).toInt(), 0);
    QCOMPARE(state.value(u"pictures"_s).toInt(), 0);
#endif
}

void TestWinScreensaver::previewInAHostWindow()
{
#ifdef Q_OS_WIN
    const HWND host = createHostWindow(152, 112);
    QVERIFY(host);
    const QString report = m_dir.filePath(u"report-p.json"_s);
    QProcess saver;
    QVERIFY(start(saver, {u"/p"_s, QString::number(quintptr(host))}, report));
    // A child window of the saver's process inside the host window.
    HWND child = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((child = FindWindowExW(host, nullptr, nullptr, nullptr)) != nullptr, 10'000);
    DWORD owner = 0;
    GetWindowThreadProcessId(child, &owner);
    QCOMPARE(qint64(owner), saver.processId());
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(report), 10'000);
    QTest::qWait(200);
    const QJsonObject state = readReport(report);
    qInfo("%s", QJsonDocument(state).toJson(QJsonDocument::Compact).constData());
    QVERIFY(state.value(u"child"_s).toBool());
    QCOMPARE(state.value(u"width"_s).toInt(), 152);
    QCOMPARE(state.value(u"height"_s).toInt(), 112);
    QCOMPARE(state.value(u"pictures"_s).toInt(), 1);
    RECT area{};
    GetWindowRect(child, &area);
    QCOMPARE(int(area.right - area.left), 152);
    QVERIFY(windowsOf(saver.processId()).isEmpty()); // no window of its own on the desktop
    // Windows closes its dialog: the preview ends.
    QElapsedTimer clock;
    clock.start();
    DestroyWindow(host);
    // Windows' dialog keeps handling messages meanwhile (the saver's window was its child): so does the test.
    QTRY_VERIFY_WITH_TIMEOUT(saver.state() == QProcess::NotRunning, 5000);
    qInfo("ended %lld ms after its host window", clock.elapsed());
    QCOMPARE(saver.exitCode(), 0);
#endif
}

void TestWinScreensaver::previewWithColonArgument()
{
#ifdef Q_OS_WIN
    const HWND host = createHostWindow(200, 150);
    QVERIFY(host);
    QProcess saver;
    QVERIFY(start(saver, {u"/P:%1"_s.arg(quintptr(host))}));
    QTRY_VERIFY_WITH_TIMEOUT(FindWindowExW(host, nullptr, nullptr, nullptr) != nullptr, 10'000);
    DestroyWindow(host);
    QTRY_VERIFY_WITH_TIMEOUT(saver.state() == QProcess::NotRunning, 5000);
    QCOMPARE(saver.exitCode(), 0);
#endif
}

void TestWinScreensaver::previewWithoutAWindow()
{
#ifdef Q_OS_WIN
    QProcess saver;
    QVERIFY(start(saver, {u"/p"_s, u"12345678"_s}));
    QVERIFY(saver.waitForFinished(10'000));
    QCOMPARE(saver.exitCode(), 0);
#endif
}

void TestWinScreensaver::settingsDialog()
{
#ifdef Q_OS_WIN
    QProcess saver;
    QVERIFY(start(saver, {u"/c:1234"_s}));
    // The album choice comes up; closing it changes nothing.
    QList<HWND> windows;
    QTRY_VERIFY_WITH_TIMEOUT(!(windows = windowsOf(saver.processId())).isEmpty(), 10'000);
    qInfo("dialog: %s", qPrintable(titleOf(windows.first())));
    QCOMPARE(titleOf(windows.first()), u"Nextcloud Photos"_s);
    PostMessageW(windows.first(), WM_CLOSE, 0, 0);
    QVERIFY(saver.waitForFinished(5000));
    QCOMPARE(saver.exitCode(), 0);
    QCOMPARE(saverSettings()->value(u"screensaver/albumId"_s).toString(), m_albumId);
#endif
}

void TestWinScreensaver::settingsWithoutAnAlbum()
{
#ifdef Q_OS_WIN
    const auto settings = saverSettings();
    const QString database = settings->value(u"screensaver/database"_s).toString();
    settings->remove(u"screensaver/database"_s);
    settings->sync();
    QProcess saver;
    QVERIFY(start(saver, {}));
    // No account known to the saver: a note to choose an album in the app first.
    QList<HWND> windows;
    QTRY_VERIFY_WITH_TIMEOUT(!(windows = windowsOf(saver.processId())).isEmpty(), 10'000);
    PostMessageW(windows.first(), WM_CLOSE, 0, 0);
    QVERIFY(saver.waitForFinished(5000));
    QCOMPARE(saver.exitCode(), 0);
    settings->setValue(u"screensaver/database"_s, database);
#endif
}

void TestWinScreensaver::settingsWhileLocked()
{
#ifdef Q_OS_WIN
    // The app lock is checked before the album titles are read: a note, no album list.
    saverSettings()->setValue(u"appLock/enabled"_s, true);
    const QString report = m_dir.filePath(u"report-c-locked.json"_s);
    QProcess saver;
    QVERIFY(start(saver, {u"/c"_s}, report));
    QVERIFY(saver.waitForFinished(15'000));
    saverSettings()->remove(u"appLock"_s);
    QCOMPARE(saver.exitCode(), 0);
    const QJsonObject state = readReport(report);
    QCOMPARE(state.value(u"mode"_s).toString(), u"c"_s);
    QVERIFY(state.value(u"locked"_s).toBool());
    QCOMPARE(state.value(u"albums"_s).toInt(), 0);
    QCOMPARE(saverSettings()->value(u"screensaver/albumId"_s).toString(), m_albumId);
#endif
}

void TestWinScreensaver::cleanupTestCase()
{
#ifdef Q_OS_WIN
    const auto settings = saverSettings();
    settings->remove(QString());
    settings->sync();
#endif
}

QTEST_MAIN(TestWinScreensaver)
#include "test_win_screensaver.moc"
