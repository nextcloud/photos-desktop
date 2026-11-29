// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AmbientWallpaper.h"

#include "AmbientQueries.h"
#include "core/AppModel.h"
#include "domain/AmbientRotation.h"
#include "media/ImagePipeline.h"
#include "platform/AmbientDesktop.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageWriter>
#include <QLocale>
#include <QLoggingCategory>
#include <QProcess>
#include <QScreen>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#include <numeric>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcAmbientWallpaper, "ncp.ambient.wallpaper")

namespace ncp::ui {

namespace {
/// The biggest screen in device pixels (the picture is cut to its shape; "Fill" covers the others).
QSize targetSize()
{
    QSize best(1920, 1080);
    qint64 bestArea = 0;
    for (const QScreen *screen : QGuiApplication::screens()) {
        const QSize size = (QSizeF(screen->size()) * screen->devicePixelRatio()).toSize();
        if (qint64(size.width()) * size.height() > bestArea) {
            bestArea = qint64(size.width()) * size.height();
            best = size;
        }
    }
    return best;
}

struct Pick
{
    AmbientQueries::Photo photo;
    QString error;
};
} // namespace

AmbientWallpaper *AmbientWallpaper::instance()
{
    static auto *wallpaper = new AmbientWallpaper(qApp);
    return wallpaper;
}

AmbientWallpaper *AmbientWallpaper::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
    return instance();
}

AmbientWallpaper::AmbientWallpaper(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    settings.beginGroup(u"wallpaper"_s);
    m_enabled = settings.value(u"enabled"_s, false).toBool();
    m_source = settings.value(u"source"_s, u"favorites"_s).toString();
    m_sourceKey = settings.value(u"sourceKey"_s).toString();
    m_sourceTitle = settings.value(u"sourceTitle"_s).toString();
    m_interval = settings.value(u"interval"_s, u"daily"_s).toString();
    m_targets = settings.value(u"targets"_s, 1).toInt();
    m_shuffle = settings.value(u"shuffle"_s, true).toBool();
    m_appliedSlot = settings.value(u"appliedSlot"_s, -1).toLongLong();
    m_appliedSource = settings.value(u"appliedSource"_s).toString();
    m_currentFile = settings.value(u"currentFile"_s).toString();
    m_currentFileId = settings.value(u"currentFileId"_s, 0).toLongLong();
    settings.endGroup();
    if (!canSetLockScreen())
        m_targets = 1;
    // Steps of at most five minutes: a computer that slept changes soon after waking.
    m_timer.setInterval(5 * 60 * 1000);
    connect(&m_timer, &QTimer::timeout, this, &AmbientWallpaper::tick);
    m_timer.start();
}

QString AmbientWallpaper::folder()
{
    return core::AppModel::dataRoot() + u"/wallpaper"_s;
}

void AmbientWallpaper::setScreensaverAlbum(const QString &albumId, const QString &title)
{
    QSettings settings;
    settings.beginGroup(u"screensaver"_s);
    if (!m_session || albumId.isEmpty()) {
        settings.remove(QString());
    } else {
        settings.setValue(u"albumId"_s, albumId);
        settings.setValue(u"title"_s, title);
        settings.setValue(u"database"_s, m_session->databasePath());
        settings.setValue(u"cache"_s, m_session->pipeline()->cacheDirectory());
    }
    settings.endGroup();
    Q_EMIT settingsChanged();
}

QString AmbientWallpaper::screensaverAlbumTitle() const
{
    return QSettings().value(u"screensaver/title"_s).toString();
}

QString AmbientWallpaper::screensaverAlbumId() const
{
    return QSettings().value(u"screensaver/albumId"_s).toString();
}

bool AmbientWallpaper::openScreensaverSettings() const
{
#ifdef Q_OS_WIN
    const QString saver = QCoreApplication::applicationDirPath() + u"/NextcloudPhotos.scr"_s;
    if (!QFileInfo::exists(saver))
        return false;
    return QProcess::startDetached(u"rundll32.exe"_s, {u"desk.cpl,InstallScreenSaver"_s, QDir::toNativeSeparators(saver)});
#else
    return false;
#endif
}

void AmbientWallpaper::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    // After the start, give the first sync a moment.
    QTimer::singleShot(4000, this, &AmbientWallpaper::tick);
}

bool AmbientWallpaper::canSetDesktop() const
{
    return platform::AmbientDesktop::support().desktop;
}

bool AmbientWallpaper::canSetLockScreen() const
{
    return platform::AmbientDesktop::support().lockScreen;
}

QString AmbientWallpaper::systemNote() const
{
    return platform::AmbientDesktop::support().note;
}

void AmbientWallpaper::save()
{
    QSettings settings;
    settings.beginGroup(u"wallpaper"_s);
    settings.setValue(u"enabled"_s, m_enabled);
    settings.setValue(u"source"_s, m_source);
    settings.setValue(u"sourceKey"_s, m_sourceKey);
    settings.setValue(u"sourceTitle"_s, m_sourceTitle);
    settings.setValue(u"interval"_s, m_interval);
    settings.setValue(u"targets"_s, m_targets);
    settings.setValue(u"shuffle"_s, m_shuffle);
    settings.setValue(u"appliedSlot"_s, m_appliedSlot);
    settings.setValue(u"appliedSource"_s, m_appliedSource);
    settings.setValue(u"currentFile"_s, m_currentFile);
    settings.setValue(u"currentFileId"_s, m_currentFileId);
    settings.endGroup();
}

void AmbientWallpaper::setEnabled(bool on)
{
    if (m_enabled == on)
        return;
    m_enabled = on;
    save();
    Q_EMIT settingsChanged();
    if (on)
        change(0);
    else
        setStatus({}, false);
}

void AmbientWallpaper::setSource(const QString &source, const QString &key, const QString &title)
{
    if (m_source == source && m_sourceKey == key && m_sourceTitle == title)
        return;
    m_source = source;
    m_sourceKey = key;
    m_sourceTitle = title;
    m_offset = 0;
    save();
    Q_EMIT settingsChanged();
    if (m_enabled)
        change(0);
}

void AmbientWallpaper::setInterval(const QString &value)
{
    if (m_interval == value || (value != u"hourly" && value != u"daily"))
        return;
    m_interval = value;
    save();
    Q_EMIT settingsChanged();
    tick();
}

void AmbientWallpaper::setTargets(int value)
{
    value = std::clamp(value, 1, 3);
    if (!canSetLockScreen())
        value = 1;
    if (m_targets == value)
        return;
    m_targets = value;
    save();
    Q_EMIT settingsChanged();
    if (m_enabled && !m_currentFile.isEmpty())
        apply(m_currentFile, m_currentFileId, m_generation);
}

void AmbientWallpaper::setShuffle(bool value)
{
    if (m_shuffle == value)
        return;
    m_shuffle = value;
    save();
    Q_EMIT settingsChanged();
}

double AmbientWallpaper::intervalSeconds() const
{
    return m_interval == u"hourly" ? 3600.0 : 86'400.0;
}

void AmbientWallpaper::setStatus(const QString &text, bool busy)
{
    m_statusText = text;
    m_busy = busy;
    Q_EMIT stateChanged();
}

void AmbientWallpaper::tick()
{
    if (!m_enabled || !m_session || m_busy)
        return;
    const qint64 slot = domain::AmbientRotation::slot(double(QDateTime::currentSecsSinceEpoch()), intervalSeconds());
    const QString sourceId = m_session->accountId() + u'|' + m_source + u'|' + m_sourceKey;
    if (slot != m_appliedSlot || sourceId != m_appliedSource)
        change(0);
}

void AmbientWallpaper::nextPicture()
{
    if (!m_session)
        return;
    ++m_offset;
    change(m_offset);
}

void AmbientWallpaper::useNow(qint64 fileId)
{
    if (m_session && fileId > 0)
        change(0, fileId);
}

void AmbientWallpaper::change(int step, qint64 onlyFileId)
{
    if (!m_session)
        return;
    const auto generation = ++m_generation;
    setStatus(tr("Preparing the picture…"), true);
    const QString path = m_session->databasePath();
    const QString accountId = m_session->accountId();
    const QString source = m_source;
    const QString key = m_sourceKey;
    const bool shuffle = m_shuffle;
    const double now = double(QDateTime::currentSecsSinceEpoch());
    const qint64 slot = domain::AmbientRotation::slot(now, intervalSeconds());
    const QSize screen = targetSize();
    const qint64 today = domain::PhotoOfDay::dayNumber(now);
    const auto recent = AmbientQueries::recentlyShown(accountId, today);
    QtConcurrent::run([path, source, key, shuffle, now, slot, step, screen, recent, onlyFileId]() -> Pick {
        Pick pick;
        try {
            auto &store = AmbientQueries::reader(path);
            if (onlyFileId > 0) {
                const auto photos = AmbientQueries::photos(store, u"ids"_s, QString::number(onlyFileId), 1);
                if (!photos.empty())
                    pick.photo = photos.front();
            } else if (source == u"photoOfDay") {
                if (const auto daily = AmbientQueries::photoOfDay(store, now, recent))
                    pick.photo = daily->photo;
            } else {
                const auto photos = AmbientQueries::photos(store, source, key, 500);
                if (!photos.empty()) {
                    const int count = int(photos.size());
                    std::vector<int> order;
                    if (shuffle) {
                        order = domain::AmbientRotation::shuffledOrder(count, domain::AmbientRotation::seed(source + u':' + key));
                    } else {
                        order.resize(size_t(count));
                        std::iota(order.begin(), order.end(), 0);
                    }
                    std::vector<domain::AmbientRotation::Orientation> orientations;
                    for (const auto &photo : photos)
                        orientations.push_back(domain::AmbientRotation::orientation(photo.width, photo.height));
                    const int position = int(((slot + step) % count + count) % count);
                    const auto chosen = domain::AmbientRotation::next(position, order, orientations,
                                                                      domain::AmbientRotation::orientation(screen.width(), screen.height()));
                    pick.photo = photos[size_t(order[size_t(chosen.value_or(position))])];
                }
            }
            if (pick.photo.fileId == 0)
                pick.error = QCoreApplication::translate("AmbientWallpaper", "There are no photos to show.");
        } catch (const store::SqlError &error) {
            pick.error = error.message();
        }
        return pick;
    }).then(this, [this, generation, slot, accountId, source, key, today, onlyFileId](Pick pick) {
        if (generation != m_generation || !m_session)
            return;
        if (!pick.error.isEmpty()) {
            setStatus(pick.error, false);
            return;
        }
        if (onlyFileId == 0) {
            m_appliedSlot = slot;
            m_appliedSource = accountId + u'|' + source + u'|' + key;
            if (source == u"photoOfDay")
                AmbientQueries::remember(accountId, today, pick.photo.fileId);
        }
        // The 4096 px preview through the pipeline (from its caches when there, else from the server).
        media::ImageKey imageKey;
        imageKey.fileId = pick.photo.fileId;
        imageKey.etag = pick.photo.etag;
        imageKey.bucket = 4096;
        imageKey.mimeType = pick.photo.mimeType;
        imageKey.path = pick.photo.collectionPath;
        imageKey.hasPreview = pick.photo.hasPreview;
        auto *pipeline = m_session->pipeline();
        const QString cacheKey = imageKey.cacheKey();
        const auto ready = [this, generation, imageKey](const QImage &image) {
            QObject::disconnect(m_loaded);
            QObject::disconnect(m_failed);
            if (generation != m_generation)
                return;
            if (image.isNull()) {
                setStatus(tr("The picture could not be loaded."), false);
                return;
            }
            const QSize screen = targetSize();
            const qint64 fileId = imageKey.fileId;
            QtConcurrent::run([image, screen, fileId]() -> QString {
                const QRect crop = domain::AmbientRotation::fillCrop(image.size(), screen);
                QImage picture = image.copy(crop);
                // Never larger than the preview: a small preview stays small (the desktop scales it).
                if (picture.width() > screen.width())
                    picture = picture.scaled(screen, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                QDir().mkpath(folder());
                const QString file = folder() + u"/wallpaper-"_s + QString::number(fileId) + u'-' +
                                     QString::number(QDateTime::currentSecsSinceEpoch()) + u".jpg"_s;
                QImageWriter writer(file, "jpg");
                writer.setQuality(90);
                if (!writer.write(picture.convertToFormat(QImage::Format_RGB32)))
                    return {};
                return file;
            }).then(this, [this, generation, fileId](const QString &file) {
                if (generation != m_generation)
                    return;
                if (file.isEmpty()) {
                    setStatus(tr("The picture could not be saved."), false);
                    return;
                }
                apply(file, fileId, generation);
            });
        };
        const QImage cached = pipeline->cached(imageKey);
        if (!cached.isNull()) {
            ready(cached);
            return;
        }
        QObject::disconnect(m_loaded);
        QObject::disconnect(m_failed);
        m_loaded = connect(pipeline, &media::ImagePipeline::loaded, this, [pipeline, imageKey, cacheKey, ready](const QString &loaded) {
            if (loaded == cacheKey)
                ready(pipeline->cached(imageKey));
        });
        m_failed = connect(pipeline, &media::ImagePipeline::failed, this, [cacheKey, ready](const QString &failed) {
            if (failed == cacheKey)
                ready(QImage());
        });
        pipeline->request(imageKey, 1);
    });
}

void AmbientWallpaper::apply(const QString &file, qint64 fileId, quint64 generation)
{
    setStatus(tr("Changing the picture…"), true);
    platform::AmbientDesktop::setPicture(file, m_targets, this, [this, file, fileId, generation](bool ok, const QString &problem) {
        if (generation != m_generation)
            return;
        if (!ok) {
            setStatus(problem.isEmpty() ? tr("The picture could not be changed.") : problem, false);
            Q_EMIT message(m_statusText);
            return;
        }
        // Keep the new file and the one before it (some desktops read the file again later).
        const QString previous = m_currentFile;
        for (const auto &entry : QDir(folder()).entryInfoList({u"wallpaper-*.jpg"_s}, QDir::Files)) {
            if (entry.absoluteFilePath() != file && entry.absoluteFilePath() != previous)
                QFile::remove(entry.absoluteFilePath());
        }
        m_currentFile = file;
        m_currentFileId = fileId;
        save();
        setStatus(tr("Changed at %1").arg(QLocale().toString(QTime::currentTime(), QLocale::ShortFormat)), false);
    });
}

} // namespace ncp::ui
