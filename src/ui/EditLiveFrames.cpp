// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditLiveFrames.h"

#include <QUrl>
#include <QVideoFrame>

#include <algorithm>
#include <cmath>

namespace ncp::ui {

EditLiveFrames::EditLiveFrames(const QString &videoPath, int maxEdge, QObject *parent)
    : QObject(parent)
    , m_path(videoPath)
    , m_maxEdge(std::max(64, maxEdge))
{
    m_player.setVideoSink(&m_sink);
    connect(&m_sink, &QVideoSink::videoFrameChanged, this, &EditLiveFrames::onFrame);
    connect(&m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::LoadedMedia && m_targets.empty()) {
            // Sample times as the Apple app picks them: evenly over the motion, the first at 0.
            const double duration = std::max<qint64>(1, m_player.duration());
            for (int i = 0; i < frameCount; ++i)
                m_targets.push_back(duration * i / frameCount);
            m_player.play();
        } else if (status == QMediaPlayer::EndOfMedia || status == QMediaPlayer::InvalidMedia) {
            finish();
        }
    });
    connect(&m_player, &QMediaPlayer::errorOccurred, this, [this] { finish(); });
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(30'000);
    connect(&m_timeout, &QTimer::timeout, this, &EditLiveFrames::finish);
}

void EditLiveFrames::start()
{
    m_timeout.start();
    m_player.setSource(QUrl::fromLocalFile(m_path));
}

void EditLiveFrames::onFrame(const QVideoFrame &frame)
{
    if (m_done || !frame.isValid() || m_targets.empty())
        return;
    // µs → ms; backends that do not stamp frames give the player's position.
    const double time = frame.startTime() >= 0 ? frame.startTime() / 1000.0 : double(m_player.position());
    if (m_next >= m_targets.size() || time + 1 < m_targets[m_next])
        return;
    const QImage image = frame.toImage();
    if (image.isNull())
        return;
    // Every sample time this frame reaches counts it (a short video with fewer frames than samples).
    while (m_next < m_targets.size() && m_targets[m_next] <= time + 1) {
        add(image);
        ++m_next;
    }
    Q_EMIT progress(double(m_next) / double(m_targets.size()));
    if (m_next >= m_targets.size())
        finish();
}

void EditLiveFrames::add(const QImage &frame)
{
    if (m_size.isEmpty()) {
        m_size = frame.size().scaled(m_maxEdge, m_maxEdge, Qt::KeepAspectRatio).boundedTo(frame.size());
        m_sum.assign(size_t(m_size.width()) * size_t(m_size.height()) * 3, 0.0f);
    }
    const QImage image = frame.scaled(m_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBX8888);
    for (int y = 0; y < m_size.height(); ++y) {
        const uchar *line = image.constScanLine(y);
        float *out = m_sum.data() + size_t(y) * size_t(m_size.width()) * 3;
        for (int x = 0; x < m_size.width(); ++x) {
            out[x * 3] += line[x * 4];
            out[x * 3 + 1] += line[x * 4 + 1];
            out[x * 3 + 2] += line[x * 4 + 2];
        }
    }
    ++m_count;
}

void EditLiveFrames::finish()
{
    if (m_done)
        return;
    m_done = true;
    m_timeout.stop();
    m_player.stop();
    if (m_count == 0) {
        Q_EMIT failed();
        return;
    }
    QImage result(m_size, QImage::Format_RGBX8888);
    for (int y = 0; y < m_size.height(); ++y) {
        uchar *line = result.scanLine(y);
        const float *in = m_sum.data() + size_t(y) * size_t(m_size.width()) * 3;
        for (int x = 0; x < m_size.width(); ++x) {
            line[x * 4] = uchar(std::clamp(in[x * 3] / m_count + 0.5f, 0.0f, 255.0f));
            line[x * 4 + 1] = uchar(std::clamp(in[x * 3 + 1] / m_count + 0.5f, 0.0f, 255.0f));
            line[x * 4 + 2] = uchar(std::clamp(in[x * 3 + 2] / m_count + 0.5f, 0.0f, 255.0f));
            line[x * 4 + 3] = 255;
        }
    }
    Q_EMIT finished(result);
}

} // namespace ncp::ui
