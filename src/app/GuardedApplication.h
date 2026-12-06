// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The last resort for an exception nobody caught: one that leaves a slot, an invokable called from QML or an event
// handler would end the app in std::terminate (and, when its cause is a full disk or a damaged database, again at
// every start). The application's `notify` — every event of every thread with a Qt event loop goes through it —
// catches it, writes it to the diagnostics log and lets the app go on. Entry points still catch what they expect
// (`SqlError`, `NetworkError`) themselves and tell the user; this is for the ones that were missed.

#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QLoggingCategory>
#include <QObject>

#include <atomic>
#include <exception>

namespace ncp::app {

/// Logs an exception that reached the event loop: the first twenty in full, then every hundredth (a handler that
/// throws on every frame must not fill the log).
inline void reportEscapedException(const char *what, const QObject *receiver, const QEvent *event)
{
    static const QLoggingCategory category("ncp.app");
    static std::atomic<int> count{0};
    const int seen = ++count;
    if (seen > 20 && seen % 100 != 0)
        return;
    qCCritical(category).nospace() << "an exception escaped an event handler (" << seen << "): " << what
                                   << " [receiver " << (receiver ? receiver->metaObject()->className() : "none")
                                   << ", event " << (event ? int(event->type()) : -1) << "]";
}

template <typename Base> class GuardedApplication : public Base
{
public:
    using Base::Base;

    bool notify(QObject *receiver, QEvent *event) override
    {
        try {
            return Base::notify(receiver, event);
        } catch (const std::exception &error) {
            reportEscapedException(error.what(), receiver, event);
        } catch (...) {
            reportEscapedException("an unknown exception", receiver, event);
        }
        return false;
    }
};

} // namespace ncp::app
