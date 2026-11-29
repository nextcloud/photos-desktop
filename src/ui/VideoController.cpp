// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoController.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMediaFormat>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcVideoController, "ncp.video")

using namespace Qt::StringLiterals;

namespace ncp::ui {

VideoController::VideoController(QObject *parent)
    : QObject(parent)
{
    // media-finish: NCP_VIDEO_AUTOPLAY=0 keeps the viewer's videos still (automation: posters, and never a sound).
    if (qEnvironmentVariable("NCP_VIDEO_AUTOPLAY") == u"0")
        m_autoPlay = false;
}

VideoController::~VideoController()
{
    stop();
}

void VideoController::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    for (const auto &connection : std::as_const(m_sessionConnections))
        disconnect(connection);
    m_sessionConnections.clear();
    m_session = session;
    if (m_session) {
        m_sessionConnections.append(connect(m_session, &core::Session::originalReady, this, [this](qint64 id, const QString &path) {
            if (id == m_fileId && m_status == u"loading")
                playFile(path);
        }));
        m_sessionConnections.append(connect(m_session, &core::Session::originalProgress, this, [this](qint64 id, double fraction) {
            if (id == m_fileId && m_status == u"loading") {
                m_progress = fraction;
                Q_EMIT progressChanged();
            }
        }));
        m_sessionConnections.append(connect(m_session, &core::Session::originalFailed, this, [this](qint64 id, const QString &text) {
            if (id == m_fileId && m_status == u"loading")
                setStatus(u"failed"_s, text);
        }));
    }
    Q_EMIT sessionChanged();
    restart();
}

void VideoController::setPlayer(QObject *player)
{
    if (m_player == player)
        return;
    if (auto *old = mediaPlayer())
        disconnect(old, nullptr, this, nullptr);
    stop();
    m_player = player;
    if (auto *p = mediaPlayer())
        connect(p, &QMediaPlayer::errorOccurred, this, &VideoController::onPlayerError);
    Q_EMIT playerChanged();
    restart();
}

void VideoController::setFileId(qint64 fileId)
{
    if (m_fileId == fileId)
        return;
    m_fileId = fileId;
    Q_EMIT fileIdChanged();
    restart();
}

QMediaPlayer *VideoController::mediaPlayer() const
{
    return qobject_cast<QMediaPlayer *>(m_player.data());
}

void VideoController::setStatus(const QString &status, const QString &message)
{
    if (m_status == status && m_message == message)
        return;
    m_status = status;
    m_message = message;
    Q_EMIT statusChanged();
}

bool VideoController::canPlay(const QString &mimeType, const QString &name)
{
    // server-verify: NCP_VIDEO_FORCE_RENDITION=1 treats every video as one the backend can't play (tests of renditions).
    if (qEnvironmentVariableIntValue("NCP_VIDEO_FORCE_RENDITION") == 1)
        return false;
    const QString mime = mimeType.toLower();
    const QString suffix = QFileInfo(name).suffix().toLower();
    std::optional<QMediaFormat::FileFormat> format;
    if (mime == u"video/webm" || suffix == u"webm")
        format = QMediaFormat::WebM;
    else if (mime == u"video/x-matroska" || suffix == u"mkv")
        format = QMediaFormat::Matroska;
    else if (mime == u"video/x-msvideo" || mime == u"video/avi" || suffix == u"avi")
        format = QMediaFormat::AVI;
    else if (mime == u"video/x-ms-wmv" || suffix == u"wmv")
        format = QMediaFormat::WMV;
    else if (mime == u"video/ogg" || suffix == u"ogv")
        format = QMediaFormat::Ogg;
    if (!format)
        return true; // MP4, QuickTime, MPEG: every backend plays these
    return QMediaFormat().supportedFileFormats(QMediaFormat::Decode).contains(*format);
}

void VideoController::stop()
{
    if (m_renditionCancel) {
        m_renditionCancel->cancel();
        m_renditionCancel.reset();
    }
    if (auto *p = mediaPlayer()) {
        p->stop();
        p->setSource(QUrl());
    }
    if (m_device) {
        m_device->close();
        m_device->deleteLater();
        m_device = nullptr;
    }
}

void VideoController::restart()
{
    stop();
    m_triedRendition = false;
    m_triedDownload = false;
    m_progress = 0;
    Q_EMIT progressChanged();
    m_item = {};
    if (!m_session || !mediaPlayer() || m_fileId <= 0) {
        setStatus(u"idle"_s);
        return;
    }
    try {
        if (const auto found = m_session->store().anyItem(m_fileId))
            m_item = *found;
    } catch (const store::SqlError &error) {
        qCWarning(lcVideoController) << error.message();
    }
    if (m_item.fileId == 0) {
        setStatus(u"failed"_s, tr("The video is no longer in your library."));
        return;
    }
    // 1. A local copy.
    const QString cached = m_session->pipeline()->cachedOriginal(m_item.fileId, m_item.etag);
    const bool playable = canPlay(m_item.mimeType, m_item.name);
    if (!cached.isEmpty() && playable) {
        playFile(cached);
        return;
    }
    // 2. A rendition for formats the backend can't decode.
    if (!playable) {
        fetchRendition();
        return;
    }
    // 3. Streamed byte ranges; 4. the downloaded original when the size is unknown.
    if (m_item.size > 0)
        stream();
    else
        download();
}

void VideoController::retry()
{
    restart();
}

void VideoController::playFile(const QString &path, const QString &status)
{
    auto *p = mediaPlayer();
    if (!p)
        return;
    if (m_device) {
        p->setSource(QUrl());
        m_device->close();
        m_device->deleteLater();
        m_device = nullptr;
    }
    setStatus(status);
    p->setSource(QUrl::fromLocalFile(path));
    if (m_autoPlay)
        p->play();
}

void VideoController::stream()
{
    auto *p = mediaPlayer();
    net::Request request;
    request.url = m_session->connection().originalUrl(m_item.path);
    request.headers = m_session->connection().standardHeaders();
    auto *device = new media::VideoStreamDevice(request, m_item.size, this);
    if (!device->open(QIODevice::ReadOnly)) {
        delete device;
        download();
        return;
    }
    m_device = device;
    connect(device, &media::VideoStreamDevice::streamFailed, this, [this, device](const QString &text) {
        if (device != m_device)
            return;
        qCInfo(lcVideoController) << "streaming failed, downloading instead:" << text;
        download();
    });
    setStatus(u"streaming"_s);
    // The name tells the backend the container (AVFoundation needs it for the content type).
    p->setSourceDevice(device, QUrl(u"stream/"_s + QString::number(m_item.fileId) + u'/' +
                                    QString::fromLatin1(QUrl::toPercentEncoding(m_item.name))));
    if (m_autoPlay)
        p->play();
}

void VideoController::download()
{
    if (m_triedDownload) {
        setStatus(u"failed"_s, tr("The video could not be played."));
        return;
    }
    m_triedDownload = true;
    if (auto *p = mediaPlayer())
        p->setSource(QUrl());
    if (m_device) {
        m_device->close();
        m_device->deleteLater();
        m_device = nullptr;
    }
    setStatus(u"loading"_s);
    m_session->requestOriginal(m_item.fileId);
}

void VideoController::fetchRendition()
{
    m_triedRendition = true;
    if (!m_session->features().has(ServerFeature::VideoRenditions)) {
        setStatus(u"unsupported"_s, tr("This video format can't be played on this computer. Download it or open it in "
                                       "the browser."));
        return;
    }
    const QString directory = m_session->pipeline()->cacheDirectory() + u"/renditions"_s;
    const QString target = directory + u'/' + QString::number(m_item.fileId) + u'-' +
                           QString::fromLatin1(QCryptographicHash::hash(m_item.etag.toUtf8(), QCryptographicHash::Md5).toHex().left(10)) +
                           u".mp4"_s;
    if (QFileInfo::exists(target)) {
        playFile(target);
        return;
    }
    setStatus(u"preparing"_s, tr("Preparing video…"));
    auto cancel = std::make_shared<net::CancelToken>();
    m_renditionCancel = cancel;
    const auto connection = m_session->connection();
    const FileId fileId = m_item.fileId;
    QPointer<VideoController> self(this);
    // The rendition is converted on the server when first asked for: 404 until it is ready (Apple §5.5.3), so ask
    // again with back-off for up to 2 minutes. It has no byte ranges yet, so it is downloaded before playing.
    auto future = QtConcurrent::run([connection, fileId, target, directory, cancel]() -> QString {
        QDir().mkpath(directory);
        // Keep the folder small: the 5 newest renditions.
        const auto old = QDir(directory).entryInfoList(QDir::Files, QDir::Time);
        for (qsizetype i = 5; i < old.size(); ++i)
            QFile::remove(old[i].filePath());
        net::Request request;
        request.url = connection.url(u"index.php/apps/photos/api/v1/video/"_s + QString::number(fileId));
        request.headers = connection.standardHeaders();
        request.timeoutMs = 300'000;
        request.downloadTo = target;
        const qint64 started = QDateTime::currentMSecsSinceEpoch();
        int delay = 3;
        while (true) {
            try {
                const auto response = net::HttpClient::forCurrentThread().send(request, cancel);
                if (response.isSuccess())
                    return {};
                if (response.status != 404)
                    return net::NetworkError::fromStatus(response.status, {})
                        .value_or(net::NetworkError(net::NetworkError::Kind::Http, {}, response.status))
                        .description();
            } catch (const net::NetworkError &error) {
                return error.kind() == net::NetworkError::Kind::Cancelled ? u"cancelled"_s : error.description();
            }
            if (QDateTime::currentMSecsSinceEpoch() - started > 120'000)
                return QCoreApplication::translate("VideoController", "The server could not convert this video.");
            for (int i = 0; i < delay * 10 && !cancel->isCancelled(); ++i)
                QThread::msleep(100);
            if (cancel->isCancelled())
                return u"cancelled"_s;
            delay = std::min(delay * 2, 30);
        }
    });
    future.then(this, [self, target, cancel](const QString &error) {
        if (!self || cancel->isCancelled() || error == u"cancelled")
            return;
        if (error.isEmpty())
            self->playFile(target);
        else
            self->setStatus(u"unsupported"_s, error);
    });
}

void VideoController::onPlayerError(QMediaPlayer::Error error, const QString &text)
{
    if (error == QMediaPlayer::NoError || m_fileId <= 0)
        return;
    qCInfo(lcVideoController) << "player error in state" << m_status << ":" << text;
    if (m_status == u"streaming") {
        download();
        return;
    }
    if (m_status == u"local" && !m_triedRendition && error == QMediaPlayer::FormatError) {
        // The backend can't decode the codec inside a container it knows.
        fetchRendition();
        return;
    }
    setStatus(u"failed"_s, text.isEmpty() ? tr("The video could not be played.") : text);
}

} // namespace ncp::ui
