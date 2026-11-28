// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The long exposure of a Live Photo (EDIT-FORMAT §4.1 step 1, Apple LivePhotoEffects.longExposure): 48 frames sampled
// evenly from the motion video and averaged, computed classically with Qt Multimedia (the video plays muted into a
// sink; the frame nearest each sample time is added up in floats).

#pragma once

#include <QImage>
#include <QMediaPlayer>
#include <QObject>
#include <QTimer>
#include <QVideoSink>

#include <vector>

namespace ncp::ui {

class EditLiveFrames : public QObject
{
    Q_OBJECT
public:
    static constexpr int frameCount = 48;

    /// `videoPath`: a local copy of the motion; the result is no larger than `maxEdge` on its long side.
    EditLiveFrames(const QString &videoPath, int maxEdge, QObject *parent = nullptr);
    void start();

    /// testdata: how often each frame (times in ms, ascending) counts when `count` sample times are spread evenly over
    /// `durationMs`, the first at 0 — every sample time a frame reaches counts it, as the player-driven sampling does.
    static std::vector<int> sampleWeights(const std::vector<double> &timesMs, double durationMs, int count = frameCount);

Q_SIGNALS:
    void progress(double fraction);
    void finished(const QImage &image);
    void failed();

private:
    void onFrame(const QVideoFrame &frame);
    void add(const QImage &image);
    void finish();

    QString m_path;
    int m_maxEdge;
    QMediaPlayer m_player;
    QVideoSink m_sink;
    QTimer m_timeout;
    std::vector<double> m_targets;
    size_t m_next = 0;
    std::vector<float> m_sum;
    QSize m_size;
    int m_count = 0;
    bool m_done = false;
};

} // namespace ncp::ui
