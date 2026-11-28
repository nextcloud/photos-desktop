// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Windows screen saver (SPEC §8.8): `NextcloudPhotos.scr /s` shows the album chosen in Settings › Wallpaper & Look
// (or with `/c`) full screen on every display, cross-fading between the previews that the app keeps on this computer;
// `/p <hwnd>` draws the same into the preview of Windows' screen saver settings. It reads the account's database and
// preview cache read-only and never touches the network; while the app lock is on it shows nothing. Unverified: it
// cannot be run on the development Mac (compile-checked there with NCP_COMPILE_SCREENSAVER=ON).

#include "media/ImagePipeline.h"
#include "store/AccountStore.h"

#include <QApplication>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QWidget>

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

    if (mode == u"c") {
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

    // Nothing while the app lock is on (SPEC §10).
    const bool locked = QSettings().value(u"appLock/enabled"_s, false).toBool();
    const QStringList files = locked ? QStringList() : cachedPreviews();

    if (mode == u"p") {
#ifdef Q_OS_WIN
        const HWND parent = reinterpret_cast<HWND>(parentWindow);
        if (!IsWindow(parent))
            return 0;
        auto *view = new SaverView(files, true);
        view->setAttribute(Qt::WA_NativeWindow);
        const HWND child = reinterpret_cast<HWND>(view->winId());
        SetParent(child, parent);
        SetWindowLongPtrW(child, GWL_STYLE, WS_CHILD | WS_VISIBLE);
        RECT area{};
        GetClientRect(parent, &area);
        view->setGeometry(0, 0, area.right - area.left, area.bottom - area.top);
        view->show();
        // The preview ends when Windows closes its dialog.
        QTimer alive;
        QObject::connect(&alive, &QTimer::timeout, &app, [parent] {
            if (!IsWindow(parent))
                QApplication::quit();
        });
        alive.start(500);
        return QApplication::exec();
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
    const int result = QApplication::exec();
    qDeleteAll(views);
    return result;
}
