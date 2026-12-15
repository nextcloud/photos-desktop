// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Entry point: single instance, native style per platform (SPEC §6.3), QML engine, image providers.

#include "GuardedApplication.h"

#include "core/AppModel.h"
#include "core/BackupModel.h"
#include "core/CaptureUploadRouter.h" // capture
#include "core/ShellInstance.h"       // win-shell
#include "core/ShellIntegration.h"
#include "core/ShellUploadBatcher.h"
#include "core/Updates.h" // packaging
#include "core/Uploads.h"
#include "platform/Autostart.h"
#include "platform/DesktopNotifier.h"
#include "platform/ShellShareTarget.h"
#include "platform/Tray.h"
#include "ui/coreqml/CoreTypes.h"
#include "ui/CsdController.h"
#include "ui/MtpImageProvider.h" // capture
#include "ui/PreviewProvider.h"
#include "ui/PublicAlbum.h"
#include "ui/TrashModel.h"
// delight-a: wallpaper shuffle and Guest Mode with the tray (SPEC-2026-11-27 §8.8, Apple §16.8)
#include "ui/AmbientWallpaper.h"
#include "ui/AppLockController.h"
#include "ui/GuestModeController.h"
#include "ui/TransferLimits.h" // media-finish

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLocale>
#include <QLoggingCategory>
#include <QPalette>
#include <QQmlError>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QStyleHints>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QTranslator>

#include <functional>

using namespace Qt::StringLiterals;

namespace {

/// Automation commands (--automation) are answered in debug builds, or with NCP_AUTOMATION=1.
bool automationAllowed()
{
#ifdef NDEBUG
    return qEnvironmentVariableIntValue("NCP_AUTOMATION") == 1;
#else
    return true;
#endif
}

bool styleAvailable(const QString &importPath)
{
    for (const auto &path : QLibraryInfo::paths(QLibraryInfo::QmlImportsPath)) {
        if (QDir(path + u'/' + importPath).exists())
            return true;
    }
    return false;
}

/// The Adwaita colours (libadwaita 1.6) for GNOME and other GTK desktops, light and dark.
QPalette adwaitaPalette(bool dark)
{
    QPalette p;
    const QColor window = dark ? QColor(0x22, 0x22, 0x26) : QColor(0xfa, 0xfa, 0xfb);
    const QColor view = dark ? QColor(0x1d, 0x1d, 0x20) : QColor(0xff, 0xff, 0xff);
    const QColor text = dark ? QColor(0xff, 0xff, 0xff) : QColor(0x00, 0x00, 0x06, 0xcc);
    const QColor button = dark ? QColor(0x36, 0x36, 0x3a) : QColor(0xeb, 0xeb, 0xed);
    const QColor accent(0x00, 0x82, 0xc9);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, view);
    p.setColor(QPalette::AlternateBase, button);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::Highlight, accent);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Accent, accent);
    p.setColor(QPalette::PlaceholderText, dark ? QColor(255, 255, 255, 120) : QColor(0, 0, 6, 110));
    p.setColor(QPalette::Mid, dark ? QColor(0x46, 0x46, 0x4a) : QColor(0xd8, 0xd8, 0xdb));
    p.setColor(QPalette::ToolTipBase, dark ? QColor(0x38, 0x38, 0x3c) : QColor(0x32, 0x32, 0x36));
    p.setColor(QPalette::ToolTipText, Qt::white);
    p.setColor(QPalette::Disabled, QPalette::Text, dark ? QColor(255, 255, 255, 90) : QColor(0, 0, 6, 90));
    p.setColor(QPalette::Disabled, QPalette::WindowText, dark ? QColor(255, 255, 255, 90) : QColor(0, 0, 6, 90));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, dark ? QColor(255, 255, 255, 90) : QColor(0, 0, 6, 90));
    return p;
}

/// share-offline: links and files the system hands to the running app (the `nextcloudphotos://` scheme and opened
/// files on the Mac arrive as QFileOpenEvent, not as arguments; SPEC §4.8). Kept until the window exists.
class OpenEventFilter : public QObject
{
public:
    std::function<bool(const QStringList &)> deliver;
    QStringList pending;

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() != QEvent::FileOpen)
            return QObject::eventFilter(watched, event);
        const auto *open = static_cast<QFileOpenEvent *>(event);
        const QString text = open->url().isLocalFile() ? open->file() : open->url().toString();
        if (!deliver || !deliver({text}))
            pending << text;
        return true;
    }
};

} // namespace

int main(int argc, char *argv[])
{
    // Data, caches and settings live in a folder of their own (`nextcloud-photos`), never in the Nextcloud desktop
    // client's `Nextcloud` folder (SPEC §5.6: the app only reads the desktop client's files).
    QApplication::setApplicationName(u"nextcloud-photos"_s);
    QApplication::setOrganizationName(QString());
    QApplication::setOrganizationDomain(u"nextcloud.com"_s);
    QGuiApplication::setApplicationDisplayName(u"Nextcloud Photos"_s);
    QApplication::setApplicationVersion(QStringLiteral(NCP_VERSION));
    QApplication::setDesktopFileName(u"com.nextcloud.photos"_s);
#ifdef Q_OS_MACOS
    // The Mac build is for development: its data stays apart from the native Apple app's.
    QApplication::setApplicationName(u"nextcloud-photos-qt"_s);
#endif
    // A profile of its own (data, caches, settings, single-instance socket) for parallel development and tests.
    const QString profile = qEnvironmentVariable("NCP_PROFILE");
    if (!profile.isEmpty())
        QApplication::setApplicationName(QApplication::applicationName() + u'-' + profile);
    // An exception that escapes a slot or an invokable is logged; the app stays up (GuardedApplication.h).
    ncp::app::GuardedApplication<QApplication> app(argc, argv);
    OpenEventFilter openEvents; // share-offline
    app.installEventFilter(&openEvents);
    QApplication::setWindowIcon(QIcon(u":/qt/qml/Nextcloud/Photos/icons/app-icon.svg"_s));

    QCommandLineParser parser;
    parser.setApplicationDescription(QApplication::translate("main", "Nextcloud Photos"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption minimized(u"minimized"_s, QApplication::translate("main", "Start in the background."));
    parser.addOption(minimized);
    // Automation for screenshots and UI smoke tests (debug builds, or NCP_AUTOMATION=1): sent to the running instance.
    QCommandLineOption automation(u"automation"_s, u"Send an automation command to the running app."_s, u"command"_s);
    parser.addOption(automation);
    // Manual upload from the command line and file-manager hooks (SPEC §4.8, SPEC-2026-11-27 §8.4; feat/qt-upload).
    QCommandLineOption upload(u"upload"_s, QApplication::translate("main", "Upload the files and folders to Nextcloud Photos."));
    parser.addOption(upload);
    QCommandLineOption album(u"album"_s, QApplication::translate("main", "Add the uploaded files to this album (created when missing)."),
                             QApplication::translate("main", "name"));
    parser.addOption(album);
    QCommandLineOption folder(u"folder"_s, QApplication::translate("main", "Upload into this folder of your Nextcloud instead of the Photos upload folder."),
                              QApplication::translate("main", "path"));
    parser.addOption(folder);
    // packaging: smoke test of a deployed build (release workflow): start, load the window, quit (SPEC §13.7).
    QCommandLineOption selfTest(u"self-test"_s, u"Start, load the main window and Settings, then quit."_s);
    selfTest.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(selfTest);
    parser.addPositionalArgument(u"files"_s, QApplication::translate("main", "Photos or links to open."), u"[files…]"_s);
    parser.process(app);
    // Local files go to the running instance with absolute paths (it has another working directory).
    QStringList arguments;
    for (const auto &argument : parser.positionalArguments()) {
        const QFileInfo info(argument);
        arguments.append(!argument.contains(u"://"_s) && info.exists() ? info.absoluteFilePath() : argument);
    }
    // win-shell: files from the Windows share sheet (MSIX share target) are uploaded like `--upload FILES…`
    // (SPEC-2026-11-27 §8.4).
    const QStringList shared = ncp::platform::ShellShareTarget::takeSharedFiles(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/shared"_s);
    arguments += shared;
    const bool uploading = parser.isSet(upload) || parser.isSet(album) || !shared.isEmpty();

    // Single instance (SPEC §4.4): a second launch hands its arguments over and exits. win-shell: launches that come
    // at once (Explorer's verb starts the app once per selected file) wait for the one that starts. The server is the
    // user's own (a private socket folder on Unix, the user's SID and an owner check on Windows), and the hand-over is
    // one JSON line, so file names with newlines stay file names.
    using HandOver = ncp::core::ShellInstance::HandOver;
    const QString serverName = ncp::core::ShellInstance::serverName(profile);
    auto instance = ncp::core::ShellInstance::connectOrLock(serverName, parser.isSet(automation) ? 0 : 15000);
    if (!instance.isInstance()) {
        QLocalSocket &socket = *instance.socket;
        if (parser.isSet(automation)) {
            HandOver command;
            command.kind = HandOver::Kind::Automation;
            command.command = parser.value(automation);
            socket.write(ncp::core::ShellInstance::encode(command));
            socket.waitForBytesWritten(1000);
            socket.waitForReadyRead(15000);
            const auto answer = socket.readAll();
            fputs(answer.constData(), stdout);
            return answer.startsWith("ok") ? 0 : 1;
        }
        // win-shell: one write. `--upload FILES… [--album NAME] [--folder PATH]` (feat/qt-upload), else files and
        // links.
        HandOver message;
        message.kind = uploading ? HandOver::Kind::Upload : HandOver::Kind::Show;
        message.items = arguments;
        if (uploading) {
            message.album = parser.value(album);
            message.folder = parser.value(folder);
        }
        socket.write(ncp::core::ShellInstance::encode(message));
        socket.waitForBytesWritten(1000);
        // win-shell: wait for the instance to confirm (it reads once its window has loaded); a launch that quits right
        // after writing could leave its hand-over unread on Windows.
        socket.waitForReadyRead(20000);
        return 0;
    }
    // An automation command is for a running app; without one it must not start the app itself.
    if (parser.isSet(automation)) {
        fputs("error: the app is not running\n", stdout);
        return 2;
    }
    // Without a server (it could not listen) this instance runs on and later launches open their own window; the name
    // is never left to someone else silently.
    QLocalServer instanceServer;
    ncp::core::ShellInstance::listen(instanceServer, serverName);

    // English plural forms first, then the user's language on top (untranslated strings stay English).
    QTranslator english;
    if (english.load(u"photos_en"_s, u":/i18n"_s))
        QApplication::installTranslator(&english);
    QTranslator translator;
    if (QLocale().language() != QLocale::English && translator.load(QLocale(), u"photos"_s, u"_"_s, u":/i18n"_s))
        QApplication::installTranslator(&translator);

    // Decoders (libheif, LibRaw) need more stack than the default of pool threads on some platforms.
    QThreadPool::globalInstance()->setStackSize(4 * 1024 * 1024);
    QThreadPool::globalInstance()->setMaxThreadCount(std::max(2, QThread::idealThreadCount() - 1));

    ncp::core::AppModel model;
    // Login links are refused while the app lock is locked.
    model.setLockCheck([] { return ncp::ui::AppLockController::instance()->locked(); });
    // Manual uploads (feat/qt-upload); destroyed before the model.
    ncp::core::Uploads uploads(&model);
    // capture: uploads from outside the app wait for the Upload dialog unless "Upload without asking" (SPEC-2026-11-27
    // §8.4).
    ncp::core::CaptureUploadRouter uploadRouter(&model, &uploads);
    // win-shell: uploads handed over in quick succession (one launch per file from Explorer) make one Upload dialog.
    ncp::core::ShellUploadBatcher uploadBatcher([&uploadRouter](const QStringList &paths, const QString &albumName, const QString &folder) {
        uploadRouter.requestPaths(paths, albumName, folder);
    }, 1000, 6000); // launches that waited for this one connect one at a time (one named-pipe instance on Windows)
    ncp::core::ShellIntegration shellIntegration;

    // Native look per platform (SPEC §6.3).
    const QString desktop = model.desktop();
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        if (desktop == u"windows")
            QQuickStyle::setStyle(u"FluentWinUI3"_s);
        else if (desktop == u"macos")
            QQuickStyle::setStyle(u"macOS"_s);
        else if (desktop == u"kde" && styleAvailable(u"org/kde/desktop"_s))
            QQuickStyle::setStyle(u"org.kde.desktop"_s);
        else if (desktop == u"gnome")
            QQuickStyle::setStyle(u"Nextcloud.Photos.Adwaita"_s); // linux-polish: Fusion with libadwaita's controls
        else
            QQuickStyle::setStyle(u"Fusion"_s);
    }
#ifdef Q_OS_LINUX
    // The desktop's icon theme (Breeze, Adwaita); when the platform names none (minimal desktops, offscreen tests) the
    // one that belongs to the look.
    if (QIcon::themeName().isEmpty() || QIcon::themeName() == u"hicolor")
        QIcon::setThemeName(desktop == u"kde" ? u"breeze"_s : u"Adwaita"_s);
#endif
    // linux-polish: a colour scheme for testing and for desktops that report none (NCP_COLOR_SCHEME=dark|light), and
    // the alpha channel the GNOME header bar's rounded window corners need (before any window exists).
    if (const auto scheme = qEnvironmentVariable("NCP_COLOR_SCHEME"); scheme == u"dark" || scheme == u"light")
        QGuiApplication::styleHints()->setColorScheme(scheme == u"dark" ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    if (ncp::ui::CsdController::enabledForDesktop(desktop))
        QQuickWindow::setDefaultAlphaBuffer(true);
    if (desktop == u"gnome") {
        const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
        QApplication::setPalette(adwaitaPalette(dark));
        QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &app,
                         [](Qt::ColorScheme scheme) { QApplication::setPalette(adwaitaPalette(scheme == Qt::ColorScheme::Dark)); });
    }

    // Backup, device import, tray and start at login (D3, SPEC-2026-11-27 §8.1–§8.3). Closing the window keeps the app
    // running while backup is on and "Keep running in the background" is set.
    ncp::core::BackupModel backup(&model);
    ncp::platform::Tray *tray = nullptr;
    // delight-a: the wallpaper shuffle keeps the app running in the background too (SPEC-2026-11-27 §8.8).
    auto *wallpaper = ncp::ui::AmbientWallpaper::instance();
    const auto applyBackground = [&app, &backup, wallpaper] {
        app.setQuitOnLastWindowClosed(!backup.keepRunningInBackground() && !wallpaper->enabled());
    };
    QObject::connect(&backup, &ncp::core::BackupModel::settingsChanged, &app, applyBackground);
    QObject::connect(wallpaper, &ncp::ui::AmbientWallpaper::settingsChanged, &app, applyBackground);
    applyBackground();
    QObject::connect(&backup, &ncp::core::BackupModel::startAtLoginChanged, &app,
                     [](bool on) { ncp::platform::Autostart::setEnabled(on); });
    if (backup.startAtLogin() && !ncp::platform::Autostart::isEnabled())
        ncp::platform::Autostart::setEnabled(true);

    // media-finish: bandwidth limits apply from the start, not only once the settings were opened.
    ncp::ui::TransferLimits::instance();

    // packaging: updates for MSI and AppImage builds (SPEC §2), never installed while transfers run.
    ncp::core::Updates updates;
    updates.setTransfersRunning([&uploads, &backup] { return uploads.running() || backup.running() || backup.importRunning(); });
    if (!parser.isSet(selfTest))
        updates.start();

    QQmlApplicationEngine engine;
    engine.addImageProvider(u"photos"_s, new ncp::ui::PreviewProvider(&model));
    engine.addImageProvider(u"local"_s, new ncp::ui::LocalImageProvider);
    engine.addImageProvider(u"glyph"_s, new ncp::ui::GlyphProvider);
    engine.addImageProvider(u"public"_s, new ncp::ui::PublicPreviewProvider); // share-offline: public albums
    engine.addImageProvider(u"trash"_s, new ncp::ui::TrashImageProvider(&model)); // core-finish: Recently deleted
    engine.addImageProvider(u"mtp"_s, new ncp::ui::MtpImageProvider); // capture: cameras and phones (SPEC §7.18)
    // Nextcloud.Photos.Core (ui/coreqml): QML's App, Uploads, UploadRouter, ShellIntegration, Backup and Updates are
    // these objects.
    ncp::ui::setCoreObjects({.app = &model,
                             .uploads = &uploads,
                             .uploadRouter = &uploadRouter,
                             .shellIntegration = &shellIntegration,
                             .backup = &backup,
                             .updates = &updates});
    // Automation (screenshots, UI smoke tests): Main.qml loads the commands only when it is allowed.
    const bool automationEnabled = automationAllowed();
    engine.setInitialProperties(
        {{u"startMinimized"_s, parser.isSet(minimized)}, {u"automationEnabled"_s, automationEnabled}});

    QObject::connect(&instanceServer, &QLocalServer::newConnection, &app, [&] {
        while (auto *socket = instanceServer.nextPendingConnection()) {
            const auto handle = [&engine, &uploadBatcher, &tray, socket, automationEnabled] {
                // win-shell: a hand-over can arrive in pieces (named pipes on Windows): it is complete with its line
                // end.
                const QByteArray data = socket->property("ncpPending").toByteArray() + socket->readAll();
                const auto message = ncp::core::ShellInstance::decode(data);
                if (!message) {
                    if (data.size() > ncp::core::ShellInstance::maximumHandOver)
                        socket->abort();
                    else
                        socket->setProperty("ncpPending", data);
                    return;
                }
                socket->setProperty("ncpPending", QByteArray());
                if (message->kind == HandOver::Kind::Invalid) {
                    socket->write("error: unknown hand-over\n");
                    socket->flush();
                    return;
                }
                QStringList files = message->items;
                // `--upload FILES… [--album NAME] [--folder PATH]` from a second launch (feat/qt-upload).
                if (message->kind == HandOver::Kind::Upload) {
                    uploadBatcher.add(files, message->album,
                                      message->folder); // capture: the Upload dialog (win-shell: batched)
                    files.clear();
                }
                if (message->kind == HandOver::Kind::Automation) {
                    if (!automationEnabled) {
                        socket->write("error: automation is off\n");
                        return;
                    }
                    const QString command = message->command;
                    auto *window = engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(engine.rootObjects().first());
                    if (!window) {
                        socket->write("error: no window\n");
                        return;
                    }
                    const QString name = command.section(u' ', 0, 0);
                    const QString argument = command.section(u' ', 1);
                    if (name == u"tray") { // D3: the tray menu cannot be screenshotted; its entries as text.
                        socket->write("ok " + (tray ? tray->menuEntries().join(u" | "_s) + (tray->isVisible() ? u" [visible]"_s : u" [hidden]"_s)
                                                    + (tray->isAvailable() ? u" [tray available]"_s : u" [no system tray]"_s) // linux-polish
                                                    : u"no tray"_s).toUtf8() + "\n");
                    } else if (name == u"notify-test") { // linux-polish: a desktop notification, to watch it on the bus
                        static auto *notifier = new ncp::platform::DesktopNotifier(QCoreApplication::instance());
                        notifier->show(u"Nextcloud Photos"_s, argument.isEmpty() ? u"Test notification"_s : argument, u"test"_s);
                        socket->write("ok sent\n");
                    } else if (name == u"screenshot-window") { // D3: other windows (Settings, Import) by title.
                        const QString title = argument.section(u'|', 0, 0);
                        const QString path = argument.section(u'|', 1);
                        QQuickWindow *found = nullptr;
                        for (QWindow *w : QGuiApplication::topLevelWindows()) {
                            if (auto *q = qobject_cast<QQuickWindow *>(w); q && q->isVisible() && q->title().contains(title))
                                found = q;
                        }
                        socket->write(found && found->grabWindow().save(path) ? "ok\n" : "error: no such window\n");
                    } else if (name == u"screenshot") {
                        const QImage image = window->grabWindow();
                        socket->write(image.save(argument) ? "ok\n" : "error: could not save\n");
                    } else if (name == u"screenshot-other") {
                        // share-offline: the newest other top-level window (a public album window).
                        QQuickWindow *other = nullptr;
                        for (auto *w : QGuiApplication::topLevelWindows()) {
                            if (auto *q = qobject_cast<QQuickWindow *>(w); q && q != window && q->isVisible())
                                other = q;
                        }
                        socket->write(other && other->grabWindow().save(argument) ? "ok\n" : "error: no window\n");
                    } else if (name == u"screenshot-secondary") {
                        // The other visible window (Settings), for screenshots of secondary windows.
                        QQuickWindow *other = nullptr;
                        for (QWindow *candidate : QGuiApplication::topLevelWindows()) {
                            if (auto *quick = qobject_cast<QQuickWindow *>(candidate); quick && quick != window && quick->isVisible())
                                other = quick;
                        }
                        socket->write(other && other->grabWindow().save(argument) ? "ok\n" : "error: no other window\n");
                    } else {
                        QVariant result;
                        QMetaObject::invokeMethod(window, "automation", Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, name),
                                                  Q_ARG(QVariant, argument));
                        socket->write("ok " + result.toString().toUtf8() + "\n");
                    }
                    socket->flush();
                    return;
                }
                for (QObject *root : engine.rootObjects()) {
                    if (auto *window = qobject_cast<QQuickWindow *>(root)) {
                        // delight-a: in Guest Mode only the guest window comes forward (links open nothing).
                        if (ncp::ui::GuestModeController::instance()->active()) {
                            QMetaObject::invokeMethod(window, "showGuestWindow");
                            continue;
                        }
                        window->show();
                        window->raise();
                        window->requestActivate();
                        if (!files.isEmpty())
                            QMetaObject::invokeMethod(window, "openArguments", Q_ARG(QVariant, files));
                    }
                }
                // win-shell: the launch quits once its hand-over has arrived (not merely been written into the pipe).
                socket->write("ok\n");
                socket->flush();
            };
            QObject::connect(socket, &QLocalSocket::readyRead, socket, handle);
            // win-shell: a launch that connected while the window was loading may have been read already (Windows named
            // pipes): its data waits in the socket without a further readyRead.
            if (socket->bytesAvailable() > 0)
                QMetaObject::invokeMethod(socket, handle, Qt::QueuedConnection);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        }
    });

    // packaging: in the smoke test, QML that fails to load (missing modules or plugins in a deployed build) fails it.
    int selfTestFailures = 0;
    if (parser.isSet(selfTest)) {
        QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app, [&selfTestFailures](const QList<QQmlError> &warnings) {
            for (const auto &warning : warnings) {
                const QString text = warning.toString();
                if (text.contains(u"is not installed"_s) || text.contains(u"is not a type"_s) ||
                    text.contains(u"Cannot load library"_s) || text.contains(u"plugin cannot be loaded"_s) ||
                    text.contains(u"No such file or directory"_s) || text.contains(u"Failed to load"_s))
                    ++selfTestFailures;
            }
        });
    }

    // win-shell: a photo opened at start shows before the account's first sync begins (SPEC-2026-11-27 §8.5).
    bool openingLocal = false;
    for (const auto &argument : uploading ? QStringList() : arguments)
        openingLocal = openingLocal || (!argument.contains(u"://"_s) && QFileInfo(argument).isFile());
    if (openingLocal)
        model.deferSessionStart(3000);
    model.restore();
    engine.loadFromModule(u"Nextcloud.Photos"_s, u"Main"_s);
    if (engine.rootObjects().isEmpty())
        return 1;
    // capture: the Upload dialog. win-shell: after the window is loaded, so launches that waited for this one (one per
    // file from Explorer) are read within the batcher's window and join the same dialog.
    if (uploading)
        uploadBatcher.add(arguments, parser.value(album), parser.value(folder));
    if (parser.isSet(selfTest)) { // packaging
        QTimer::singleShot(1500, &app, [&engine] {
            if (auto *window = engine.rootObjects().first())
                QMetaObject::invokeMethod(window, "openSettingsPage", Q_ARG(QVariant, u"about"_s));
        });
        QTimer::singleShot(5000, &app, [&selfTestFailures] {
            const QString line = u"self-test: %1, %2, %3 QML load failure(s)\n"_s.arg(QGuiApplication::platformName(), QQuickStyle::name())
                                     .arg(selfTestFailures);
            fputs(line.toUtf8().constData(), stdout);
            fflush(stdout);
            QCoreApplication::exit(selfTestFailures == 0 ? 0 : 3);
        });
    }
    ncp::platform::Tray trayIcon(&backup, [&engine] {
        for (QObject *root : engine.rootObjects()) {
            if (auto *window = qobject_cast<QQuickWindow *>(root)) {
                if (ncp::ui::GuestModeController::instance()->active()) { // delight-a
                    QMetaObject::invokeMethod(window, "showGuestWindow");
                    continue;
                }
                window->show();
                window->raise();
                window->requestActivate();
            }
        }
    });
    tray = &trayIcon;
    // Quit asks first while uploads run (the question is in the main window, which Guest Mode keeps closed).
    trayIcon.setQuitHandler([&uploads] {
        if (ncp::ui::GuestModeController::instance()->active())
            QCoreApplication::quit();
        else
            uploads.requestQuit();
    });
    // delight-a: "Next Wallpaper" while the shuffle is on; Guest Mode leaves Open and Quit only.
    const auto applyAmbientTray = [&trayIcon, wallpaper] {
        trayIcon.setWallpaperShuffle(wallpaper->enabled(), [wallpaper] { wallpaper->nextPicture(); });
        trayIcon.setRestricted(ncp::ui::GuestModeController::instance()->active());
    };
    QObject::connect(wallpaper, &ncp::ui::AmbientWallpaper::settingsChanged, &trayIcon, applyAmbientTray);
    QObject::connect(ncp::ui::GuestModeController::instance(), &ncp::ui::GuestModeController::activeChanged, &trayIcon, applyAmbientTray);
    applyAmbientTray();
    // share-offline: links given on the command line or by the system (SPEC §4.8).
    openEvents.deliver = [&engine](const QStringList &items) {
        auto *window = engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().first();
        if (!window)
            return false;
        QMetaObject::invokeMethod(window, "openArguments", Qt::QueuedConnection, Q_ARG(QVariant, items));
        return true;
    };
    // Local files given at start go to the local viewer with absolute paths (SPEC-2026-11-27 §8.5); links stay as they
    // are.
    QStringList startItems;
    for (const auto &argument : uploading ? QStringList() : parser.positionalArguments())
        startItems.append(QFileInfo::exists(argument) ? QFileInfo(argument).absoluteFilePath() : argument);
    startItems += openEvents.pending;
    openEvents.pending.clear();
    if (!startItems.isEmpty())
        openEvents.deliver(startItems);
    return QApplication::exec();
}
