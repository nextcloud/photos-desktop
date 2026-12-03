// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Windows screen saver (SPEC-2026-11-27 §8.8): `NextcloudPhotos.scr /s` shows the album chosen in Settings ›
// Wallpaper & Look (or with `/c`) full screen on every display, cross-fading between the previews that the app keeps on
// this computer;
// `/p <hwnd>` draws the same into the preview of Windows' screen saver settings. It reads the account's database and
// preview cache read-only and never touches the network; while the app lock is on it shows nothing. win-verify: run
// on GitHub's Windows runners by tests/test_win_screensaver.cpp (`/s`, `/p` in a window of the test, `/c`); compiled
// on the development Mac with NCP_COMPILE_SCREENSAVER=ON.

#include "media/ImagePipeline.h"
#include "store/AccountStore.h"

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#include <functional>
#include <random>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace {

struct Slide
{
    qint64 fileId = 0;
    QString etag;
};

/// The album's photos whose preview is on disk (largest first), read-only.
QStringList cachedPreviews()
{
    QSettings settings;
    settings.beginGroup(u"screensaver"_s);
    const QString database = settings.value(u"database"_s).toString();
    const QString cache = settings.value(u"cache"_s).toString();
    const QString albumId = settings.value(u"albumId"_s).toString();
    settings.endGroup();
    QStringList files;
    if (database.isEmpty() || albumId.isEmpty() || !QFileInfo::exists(database))
        return files;
    try {
        ncp::store::AccountStore store(database, ncp::store::Database::Mode::ReadOnly);
        auto statement = store.db().prepare(
            u"SELECT m.fileId, m.etag FROM albumItem ai JOIN media m ON m.fileId = ai.fileId "
            u"WHERE ai.albumId = ? AND m.kind = 'image' AND m.isArchived = 0 AND m.isLivePhotoVideo = 0 ORDER BY ai.position"_s);
        statement.bind(1, albumId);
        while (statement.step()) {
            ncp::media::ImageKey key;
            key.fileId = statement.int64(0);
            key.etag = statement.text(1);
            for (const int bucket : {4096, 1024, 256}) {
                key.bucket = bucket;
                const QString path = ncp::media::CachePaths::preview(cache, key);
                if (QFileInfo::exists(path)) {
                    files.append(path);
                    break;
                }
            }
        }
    } catch (const ncp::store::SqlError &) {
        return {};
    }
    return files;
}

#ifdef Q_OS_WIN
/// win-verify: ends the preview as soon as Windows destroys its window (with the dialog it lives in).
class PreviewEndFilter : public QAbstractNativeEventFilter
{
public:
    explicit PreviewEndFilter(HWND window)
        : m_window(window)
    {
    }
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
        const auto *msg = static_cast<const MSG *>(message);
        if (msg->hwnd == m_window && msg->message == WM_DESTROY)
            ExitProcess(0);
        return false;
    }

private:
    HWND m_window;
};
#endif

/// win-verify: `NCP_SCREENSAVER_REPORT=<file>` writes what the saver shows after `NCP_SCREENSAVER_REPORT_MS`
/// (default 3000) milliseconds, for tests; with `quit` it ends the saver afterwards.
void reportLater(const std::function<QJsonObject()> &state, bool quit)
{
    const QString path = qEnvironmentVariable("NCP_SCREENSAVER_REPORT");
    if (path.isEmpty())
        return;
    const int delay = qEnvironmentVariableIsSet("NCP_SCREENSAVER_REPORT_MS") ? qEnvironmentVariableIntValue("NCP_SCREENSAVER_REPORT_MS") : 3000;
    QTimer::singleShot(delay, qApp, [path, state, quit] {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(QJsonDocument(state()).toJson(QJsonDocument::Compact));
        file.close();
        if (quit) {
            // quit() does nothing outside QApplication::exec(); a message box runs its own loop and ends when closed.
            if (QWidget *modal = QApplication::activeModalWidget())
                modal->close();
            QApplication::quit();
        }
    });
}

QList<std::pair<QString, QString>> albums()
{
    QList<std::pair<QString, QString>> result;
    const QString database = QSettings().value(u"screensaver/database"_s).toString();
    if (database.isEmpty() || !QFileInfo::exists(database))
        return result;
    try {
        ncp::store::AccountStore store(database, ncp::store::Database::Mode::ReadOnly);
        for (const auto &album : store.albums())
            result.append({album.id(), album.title});
    } catch (const ncp::store::SqlError &) {
    }
    return result;
}

/// One display's slideshow.
class SaverView : public QWidget
{
public:
    SaverView(const QStringList &files, bool preview, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_files(files)
        , m_preview(preview)
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
        setMouseTracking(true);
        setCursor(Qt::BlankCursor);
        std::shuffle(m_files.begin(), m_files.end(), std::mt19937(std::random_device()()));
        connect(&m_next, &QTimer::timeout, this, [this] { advance(); });
        connect(&m_fade, &QTimer::timeout, this, [this] {
            m_progress = std::min(1.0, m_progress + 0.04);
            if (m_progress >= 1.0)
                m_fade.stop();
            update();
        });
        m_next.start(10'000);
        advance();
    }

    /// A picture is on screen (win-verify: the test report).
    bool showsPicture() const { return !m_current.isNull(); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (!m_previous.isNull() && m_progress < 1.0) {
            painter.setOpacity(1.0 - m_progress);
            draw(painter, m_previous);
        }
        painter.setOpacity(m_progress);
        draw(painter, m_current);
    }
    // Any input ends the full-screen saver (not the preview).
    void keyPressEvent(QKeyEvent *) override { quit(); }
    void mousePressEvent(QMouseEvent *) override { quit(); }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_lastMouse.isNull())
            m_lastMouse = event->globalPosition().toPoint();
        else if ((event->globalPosition().toPoint() - m_lastMouse).manhattanLength() > 8)
            quit();
    }

private:
    void quit()
    {
        if (!m_preview)
            QApplication::quit();
    }
    void advance()
    {
        if (m_files.isEmpty())
            return;
        m_previous = m_current;
        m_current = QImage(m_files.at(m_index % m_files.size()));
        ++m_index;
        m_progress = m_previous.isNull() ? 1.0 : 0.0;
        if (m_progress < 1.0)
            m_fade.start(40);
        update();
    }
    void draw(QPainter &painter, const QImage &image)
    {
        if (image.isNull())
            return;
        const QSize size = image.size().scaled(this->size(), Qt::KeepAspectRatio);
        painter.drawImage(QRect(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size), image);
    }

    QStringList m_files;
    bool m_preview = false;
    QImage m_current;
    QImage m_previous;
    int m_index = 0;
    double m_progress = 1.0;
    QTimer m_next;
    QTimer m_fade;
    QPoint m_lastMouse;
};

} // namespace

int main(int argc, char *argv[])
{
    // The app's own settings (the same names as src/app/main.cpp).
    QApplication::setApplicationName(u"nextcloud-photos"_s);
    QApplication::setOrganizationName(QString());
    QApplication::setOrganizationDomain(u"nextcloud.com"_s);
    // win-verify: the app's profile (NCP_PROFILE), so tests and parallel development builds keep their own settings.
    if (const QString profile = qEnvironmentVariable("NCP_PROFILE"); !profile.isEmpty())
        QApplication::setApplicationName(QApplication::applicationName() + u'-' + profile);
    QApplication app(argc, argv);

    // "/s", "/c", "/c:1234", "/p 1234", "/p:1234" (any case); no argument means the settings.
    QString mode = u"c"_s;
    quintptr parentWindow = 0;
    const QStringList arguments = QApplication::arguments().mid(1);
    if (!arguments.isEmpty()) {
        const QString first = arguments.first().toLower();
        mode = first.mid(1, 1);
        if (first.size() > 3 && first.at(2) == u':')
            parentWindow = first.mid(3).toULongLong();
        else if (arguments.size() > 1)
            parentWindow = arguments.at(1).toULongLong();
    }

    // Nothing while the app lock is on (SPEC §8): no photos, and no album titles in the settings either.
    const bool locked = QSettings().value(u"appLock/enabled"_s, false).toBool();

    if (mode == u"c") {
        if (locked) {
            reportLater([] { return QJsonObject{{u"mode"_s, u"c"_s}, {u"locked"_s, true}, {u"albums"_s, 0}}; }, true);
            QMessageBox::information(
                nullptr, QApplication::translate("Screensaver", "Nextcloud Photos"),
                QApplication::translate("Screensaver",
                                        "Nextcloud Photos is locked. Choose the album in the app's settings."));
            return 0;
        }
        const auto list = albums();
        if (list.isEmpty()) {
            QMessageBox::information(nullptr, QApplication::translate("Screensaver", "Nextcloud Photos"),
                                     QApplication::translate("Screensaver", "Choose an album in Nextcloud Photos › Settings › Wallpaper & Look first."));
            return 0;
        }
        QStringList titles;
        const QString current = QSettings().value(u"screensaver/albumId"_s).toString();
        int currentIndex = 0;
        for (int i = 0; i < list.size(); ++i) {
            titles.append(list.at(i).second);
            if (list.at(i).first == current)
                currentIndex = i;
        }
        bool ok = false;
        const QString chosen = QInputDialog::getItem(nullptr, QApplication::translate("Screensaver", "Nextcloud Photos"),
                                                     QApplication::translate("Screensaver", "Album"), titles, currentIndex, false, &ok);
        if (ok) {
            const int index = int(titles.indexOf(chosen));
            QSettings settings;
            settings.setValue(u"screensaver/albumId"_s, list.at(index).first);
            settings.setValue(u"screensaver/title"_s, list.at(index).second);
        }
        return 0;
    }

    const QStringList files = locked ? QStringList() : cachedPreviews();

    if (mode == u"p") {
#ifdef Q_OS_WIN
        const HWND parent = reinterpret_cast<HWND>(parentWindow);
        if (!IsWindow(parent))
            return 0;
        auto *view = new SaverView(files, true);
        // win-verify: a child of Windows' preview through Qt (QWindow::fromWinId), so that Qt knows the window is
        // embedded (child style, coordinates relative to the parent).
        view->setWindowFlags(Qt::FramelessWindowHint);
        view->winId();
        QWindow *host = QWindow::fromWinId(WId(parent));
        view->windowHandle()->setParent(host);
        RECT area{};
        GetClientRect(parent, &area);
        view->setGeometry(0, 0, area.right - area.left, area.bottom - area.top);
        view->show();
        reportLater([view, parent, files] {
            const HWND child = reinterpret_cast<HWND>(view->winId());
            return QJsonObject{{u"mode"_s, u"p"_s},
                               {u"files"_s, int(files.size())},
                               {u"pictures"_s, view->showsPicture() ? 1 : 0},
                               {u"width"_s, view->width()},
                               {u"height"_s, view->height()},
                               {u"child"_s, GetParent(child) == parent && (GetWindowLongPtrW(child, GWL_STYLE) & WS_CHILD) != 0}};
        }, false);
        // The preview ends when Windows closes its dialog. win-verify: the dialog's window takes ours (its child) with
        // it, and an orderly Qt shutdown then never ended (seen on the CI runner); there is nothing to save, so the
        // process ends at once: on our window's WM_DESTROY, or when the timer sees the parent gone.
        const HWND child = reinterpret_cast<HWND>(view->winId());
        PreviewEndFilter endFilter(child);
        app.installNativeEventFilter(&endFilter);
        QTimer alive;
        QObject::connect(&alive, &QTimer::timeout, &app, [parent] {
            if (!IsWindow(parent))
                ExitProcess(0);
        });
        alive.start(500);
        const int result = QApplication::exec();
        delete view;
        return result;
#else
        Q_UNUSED(parentWindow)
        return 0;
#endif
    }

    // "/s": every display.
    QList<QPointer<SaverView>> views;
    for (QScreen *screen : QGuiApplication::screens()) {
        auto *view = new SaverView(files, false);
        view->setGeometry(screen->geometry());
        view->setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        view->showFullScreen();
        views.append(view);
    }
    reportLater([&views, files, locked] {
        int pictures = 0;
        bool covered = true;
        for (const auto &view : std::as_const(views)) {
            pictures += view && view->showsPicture() ? 1 : 0;
            covered = covered && view && view->isFullScreen() && view->screen() && view->geometry() == view->screen()->geometry();
        }
        return QJsonObject{{u"mode"_s, u"s"_s},
                           {u"screens"_s, int(QGuiApplication::screens().size())},
                           {u"views"_s, int(views.size())},
                           {u"files"_s, int(files.size())},
                           {u"pictures"_s, pictures},
                           {u"fullScreen"_s, covered},
                           {u"locked"_s, locked}};
    }, true);
    const int result = QApplication::exec();
    qDeleteAll(views);
    return result;
}
