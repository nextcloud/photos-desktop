// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PerfProbe.h"
#include "PhotoGrid.h"

#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QQuickItem>
#include <QScreen>

#include <algorithm>
#include <cmath>

#if defined(Q_OS_MACOS)
#include <mach/mach.h>
#elif defined(Q_OS_WIN)
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <windows.h>
#include <psapi.h>
#endif

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
/// Started while the program is loaded (static initialisation), before main().
QElapsedTimer &processClock()
{
    static QElapsedTimer clock = [] {
        QElapsedTimer timer;
        timer.start();
        return timer;
    }();
    return clock;
}
[[maybe_unused]] const bool clockStarted = (processClock(), true);
} // namespace

PerfProbe::PerfProbe(QObject *parent)
    : QObject(parent)
{
}

double PerfProbe::uptimeMs()
{
    return double(processClock().nsecsElapsed()) / 1e6;
}

double PerfProbe::residentBytes()
{
#if defined(Q_OS_MACOS)
    // The physical footprint (what Activity Monitor shows as Memory): resident pages minus what is purgeable or shared,
    // GPU memory of the process included (unified memory).
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        return double(info.phys_footprint);
    return 0;
#elif defined(Q_OS_LINUX)
    QFile statm(u"/proc/self/statm"_s);
    if (!statm.open(QIODevice::ReadOnly))
        return 0;
    const auto fields = statm.readAll().split(' ');
    return fields.size() > 1 ? fields.at(1).toDouble() * 4096.0 : 0;
#elif defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        return double(counters.WorkingSetSize);
    return 0;
#else
    return 0;
#endif
}

double PerfProbe::percentile(std::vector<double> sorted, double p)
{
    if (sorted.empty())
        return 0;
    std::sort(sorted.begin(), sorted.end());
    const double rank = std::clamp(p, 0.0, 1.0) * double(sorted.size() - 1);
    const size_t low = size_t(std::floor(rank));
    const size_t high = std::min(sorted.size() - 1, low + 1);
    return sorted[low] + (sorted[high] - sorted[low]) * (rank - double(low));
}

void PerfProbe::attach(QQuickWindow *window)
{
    if (!window || m_window == window)
        return;
    m_window = window;
    // The render thread: frame swaps and the time the scene graph takes to render.
    connect(window, &QQuickWindow::beforeRendering, this, [this] { m_renderStart = uptimeMs(); }, Qt::DirectConnection);
    connect(window, &QQuickWindow::afterRendering, this, [this] {
        const double took = uptimeMs() - m_renderStart;
        QMutexLocker lock(&m_mutex);
        if (m_recording)
            m_renderTimes.push_back(took);
    }, Qt::DirectConnection);
    connect(window, &QQuickWindow::frameSwapped, this, [this] { frameSwapped(uptimeMs()); }, Qt::DirectConnection);
}

void PerfProbe::frameSwapped(double atMs)
{
    {
        QMutexLocker lock(&m_mutex);
        if (m_recording) {
            m_swaps.push_back(atMs);
            if (m_swaps.size() % 30 == 0)
                m_peakResident = std::max(m_peakResident, residentBytes());
        }
    }
    if (m_firstGridMs < 0)
        QMetaObject::invokeMethod(this, [this, atMs] { checkFirstGrid(atMs); }, Qt::QueuedConnection);
}

void PerfProbe::checkFirstGrid(double swappedAtMs)
{
    if (m_firstGridMs >= 0 || !m_window || !m_window->contentItem())
        return;
    // The item tree (pages pushed on a StackView are not QObject children of the window's items).
    QList<PhotoGrid *> grids;
    QList<QQuickItem *> pending{m_window->contentItem()};
    while (!pending.isEmpty()) {
        QQuickItem *item = pending.takeLast();
        if (auto *grid = qobject_cast<PhotoGrid *>(item))
            grids.append(grid);
        else if (item->isVisible())
            pending.append(item->childItems());
    }
    for (PhotoGrid *grid : grids) {
        if (!grid->isVisible() || !grid->model() || grid->model()->count() == 0)
            continue;
        const auto [shown, exact] = grid->tileCounts();
        // Every tile in view shows its preview; 90 % is accepted because a video or RAW file without a server preview
        // stays a placeholder (they are a few per screen in the test library).
        if (shown > 0 && exact * 10 >= shown * 9) {
            m_firstGridMs = swappedAtMs;
            Q_EMIT firstGridChanged();
            return;
        }
    }
}

void PerfProbe::startRecording()
{
    QMutexLocker lock(&m_mutex);
    m_swaps.clear();
    m_renderTimes.clear();
    m_recording = true;
    m_peakResident = residentBytes();
}

QString PerfProbe::stopRecording()
{
    std::vector<double> swaps, renders;
    {
        QMutexLocker lock(&m_mutex);
        m_recording = false;
        swaps.swap(m_swaps);
        renders.swap(m_renderTimes);
        m_peakResident = std::max(m_peakResident, residentBytes());
    }
    std::vector<double> intervals;
    for (size_t i = 1; i < swaps.size(); ++i)
        intervals.push_back(swaps[i] - swaps[i - 1]);
    const double refresh = m_window && m_window->screen() ? m_window->screen()->refreshRate() : 60.0;
    const double period = 1000.0 / (refresh > 0 ? refresh : 60.0);
    int dropped = 0, long2 = 0;
    for (const double interval : intervals) {
        if (interval > period * 1.5)
            dropped += int(std::lround(interval / period)) - 1;
        if (interval > period * 2.5)
            ++long2;
    }
    const auto round2 = [](double v) { return std::round(v * 100) / 100; };
    const QJsonObject result{{u"frames"_s, int(swaps.size())},
                             {u"refreshHz"_s, round2(refresh)},
                             {u"intervalP50"_s, round2(percentile(intervals, 0.5))},
                             {u"intervalP95"_s, round2(percentile(intervals, 0.95))},
                             {u"intervalP99"_s, round2(percentile(intervals, 0.99))},
                             {u"intervalMax"_s, round2(intervals.empty() ? 0 : *std::max_element(intervals.begin(), intervals.end()))},
                             {u"droppedFrames"_s, dropped},
                             {u"stallsOver2Frames"_s, long2},
                             {u"renderP50"_s, round2(percentile(renders, 0.5))},
                             {u"renderP95"_s, round2(percentile(renders, 0.95))},
                             {u"residentMB"_s, round2(m_peakResident / (1024 * 1024))}};
    return QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact));
}

} // namespace ncp::ui
