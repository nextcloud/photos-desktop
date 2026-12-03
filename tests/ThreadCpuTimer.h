// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The CPU time of the calling thread, for the performance budgets of single-threaded code in unit tests. Wall-clock
// time made those checks fail whenever the machine was busy (parallel ctest, other builds); the CPU time the code
// itself uses stays the same under load, so a budget still catches a real slowdown.

#include <QtGlobal>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// windows.h defines these as empty macros, and the tests use them as names.
#undef near
#undef far
#else
#include <time.h>
#endif

class ThreadCpuTimer
{
public:
    void start() { m_start = now(); }
    void restart() { m_start = now(); }
    /// Milliseconds of this thread's CPU time since start().
    qint64 elapsed() const { return (now() - m_start) / 1'000'000; }
    qint64 nsecsElapsed() const { return now() - m_start; }

private:
    static qint64 now()
    {
#ifdef Q_OS_WIN
        FILETIME creation, exit, kernel, user;
        GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user);
        const auto ticks = [](const FILETIME &t) { return (qint64(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        return (ticks(kernel) + ticks(user)) * 100; // 100 ns units
#else
        timespec ts{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
        return qint64(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
#endif
    }

    qint64 m_start = now();
};
