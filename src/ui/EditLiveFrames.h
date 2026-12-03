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

#include <atomic>
#include <memory>
#include <vector>

namespace ncp::ui {

class EditLiveFrames : public QObject
{
    Q_OBJECT
public:
    static constexpr int frameCount = 48;

    /// `videoPath`: a local copy of the motion; the result is no larger than `maxEdge` on its long side.
    EditLiveFrames(const QString &videoPath, int maxEdge, QObject *parent = nullptr);
    /// Stops a calculation still running on a worker thread (it holds only the shared sums, never this object).
    ~EditLiveFrames() override;
    void start();

    /// testdata: how often each frame (times in ms, ascending) counts when `count` sample times are spread evenly over
    /// `durationMs`, the first at 0 — every sample time a frame reaches counts it, as the player-driven sampling does.
    static std::vector<int> sampleWeights(const std::vector<double> &timesMs, double durationMs, int count = frameCount);

Q_SIGNALS:
    void progress(double fraction);
    void finished(const QImage &image);
    void failed();

private:
    /// The frames added up so far. Shared with the worker thread that reads the motion (macOS), which may outlive this
    /// object: it checks `cancelled` and touches nothing else.
    struct Sum
    {
        explicit Sum(int edge)
            : maxEdge(edge)
        {
        }
        void add(const QImage &image);
        const int maxEdge;
        std::vector<float> values;
        QSize size;
        int count = 0;
        std::atomic<bool> cancelled = false;
    };

    void onFrame(const QVideoFrame &frame);
    void finish();

    QString m_path;
    QMediaPlayer m_player;
    QVideoSink m_sink;
    QTimer m_timeout;
    std::vector<double> m_targets;
    size_t m_next = 0;
    std::shared_ptr<Sum> m_sum;
    bool m_done = false;
};

} // namespace ncp::ui
