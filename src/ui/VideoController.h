// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Feeds a QML MediaPlayer with a video of the library (SPEC §5.5, Apple §5.5.3): a cached original first; otherwise
// streamed through `VideoStreamDevice` (byte ranges with the app's HttpClient), so playback starts before a download
// would have finished; the downloaded original when streaming fails; and the server's MP4 rendition (feature
// `videoRenditions`) for formats the platform's media backend can't play (WebM, Matroska, AVI).

#pragma once

#include "core/Session.h"
#include "media/VideoStream.h"
#include "SessionBound.h"

#include <QMediaPlayer>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

class VideoController : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QObject *player READ player WRITE setPlayer NOTIFY playerChanged)
    Q_PROPERTY(qint64 fileId READ fileId WRITE setFileId NOTIFY fileIdChanged)
    Q_PROPERTY(bool autoPlay MEMBER m_autoPlay NOTIFY autoPlayChanged)
    /// idle, loading (downloading), streaming, local, preparing (rendition queued), unsupported, failed.
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString message READ message NOTIFY statusChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY statusChanged)

public:
    explicit VideoController(QObject *parent = nullptr);
    ~VideoController() override;

    QObject *player() const { return m_player; }
    void setPlayer(QObject *player);
    qint64 fileId() const { return m_fileId; }
    void setFileId(qint64 fileId);
    QString status() const { return m_status; }
    QString message() const { return m_message; }
    double progress() const { return m_progress; }
    bool ready() const { return m_status == u"streaming" || m_status == u"local"; }

    /// Starts again from the beginning (after a failure).
    Q_INVOKABLE void retry();
    /// Bytes fetched by the stream so far (diagnostics, automation).
    Q_INVOKABLE qint64 bytesStreamed() const { return m_device ? m_device->bytesFetched() : 0; }

    /// Whether the platform's media backend decodes a container (by MIME type and name).
    static bool canPlay(const QString &mimeType, const QString &name);

Q_SIGNALS:
    void sessionChanged();
    void playerChanged();
    void fileIdChanged();
    void autoPlayChanged();
    void statusChanged();
    void progressChanged();

private:
    void restart();
    void stop();
    void setStatus(const QString &status, const QString &message = {});
    void playFile(const QString &path, const QString &status = QStringLiteral("local"));
    void stream();
    void download();
    void fetchRendition();
    void onPlayerError(QMediaPlayer::Error error, const QString &text);
    QMediaPlayer *mediaPlayer() const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QPointer<QObject> m_player;
    qint64 m_fileId = 0;
    bool m_autoPlay = true;
    MediaItem m_item;
    QString m_status = QStringLiteral("idle");
    QString m_message;
    double m_progress = 0;
    QPointer<media::VideoStreamDevice> m_device;
    net::CancelTokenPtr m_renditionCancel;
    bool m_triedRendition = false;
    bool m_triedDownload = false;
    QList<QMetaObject::Connection> m_sessionConnections;
};

} // namespace ncp::ui
