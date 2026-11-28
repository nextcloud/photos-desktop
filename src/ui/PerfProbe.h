// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: measuring the §12 budgets in the running app (automation `d8-perf …`, docs/PERFORMANCE.md):
//   - cold start: from the process's start to the first frame on screen in which (at least 90 % of) the tiles in view show
//     their previews ("cached timeline visible");
//   - frames: the intervals between frames (QQuickWindow::frameSwapped) and the render thread's time per frame
//     (beforeRendering → afterRendering) while a scroll runs; dropped frames are intervals above 1.5 refresh periods;
//   - memory: the process's resident size (sampled each frame while recording), and the decoded previews in memory.

#pragma once

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickWindow>

#include <vector>

namespace ncp::ui {

class PerfProbe : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    /// Milliseconds from the process's start to the first complete grid on screen (-1 until then).
    Q_PROPERTY(double firstGridMs READ firstGridMs NOTIFY firstGridChanged)

public:
    explicit PerfProbe(QObject *parent = nullptr);

    double firstGridMs() const { return m_firstGridMs; }

    /// Starts watching a window (frames; the first complete grid).
    Q_INVOKABLE void attach(QQuickWindow *window);
    Q_INVOKABLE void startRecording();
    /// Frame statistics since startRecording as JSON.
    Q_INVOKABLE QString stopRecording();
    /// The process's resident memory in bytes (0 where unknown).
    Q_INVOKABLE static double residentBytes();
    /// Milliseconds since the process started.
    Q_INVOKABLE static double uptimeMs();

    /// Percentile of sorted values (pure; tests).
    static double percentile(std::vector<double> sorted, double p);

Q_SIGNALS:
    void firstGridChanged();

private:
    void frameSwapped(double atMs);
    void checkFirstGrid(double swappedAtMs);

    QPointer<QQuickWindow> m_window;
    double m_firstGridMs = -1;
    QMutex m_mutex;
    bool m_recording = false;
    std::vector<double> m_swaps;       // guarded by m_mutex
    std::vector<double> m_renderTimes; // guarded by m_mutex
    double m_renderStart = 0;          // render thread only
    double m_peakResident = 0;
};

} // namespace ncp::ui
