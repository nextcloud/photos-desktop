// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The runner of the folder rules (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.4). A run plans on a worker thread with
// a reader connection (the planner picks the photos), takes the lease `/.nextcloud-photos/folder-rules.lock` in the
// user's files there (the Apple app's lease: holder, device, expiry 10 minutes; a conditional write, so one device
// acts at a time), queues the actions through the account's writer connection on the thread the runner lives on
// (moves into date folders, album additions; albums are created when missing; SPEC §4.2.4, §4.3), logs the run and
// releases the lease. The caller asks the outbox to run when `finished` reports a count.

#pragma once

#include "domain/FolderRule.h"
#include "net/Client.h"
#include "store/AccountStore.h"

#include <QObject>

#include <optional>

namespace ncp::core {

class FolderRuleRunner : public QObject
{
    Q_OBJECT
public:
    /// `writer` is the account's writer connection (the session's store); it must outlive the runner.
    FolderRuleRunner(store::AccountStore &writer, net::ServerConnection connection, QObject *parent = nullptr);

    bool running() const { return m_running; }
    /// Starts a run (nothing when one is running); `finished` follows. `holder` is this installation's id for the
    /// lease, `device` the name other devices and the log show.
    void run(const QString &holder, const QString &device);

    // MARK: The steps of a run (synchronous; for the runner's worker and the tests)

    struct Plan
    {
        QList<domain::FolderRule> rules;
        QList<domain::FolderRulePlanner::Step> steps;
    };
    struct Result
    {
        int count = 0;
        QString error;
    };
    /// The runnable rules and what they would act on now.
    static Plan plan(store::Database &db);
    /// Takes the lease; returns its ETag (to release it), nothing when another device holds it (`heldBy`). Throws
    /// `net::NetworkError`.
    static std::optional<QString> acquireLease(const net::DavClient &dav, const QString &holder, const QString &device,
                                               QString *heldBy);
    /// Gives the lease back (it expires by itself when that fails).
    static void releaseLease(const net::DavClient &dav, const QString &etag);
    /// Queues the steps in the outbox, notes what each rule handled and logs the run; returns how many photos.
    static int apply(store::AccountStore &writer, const Plan &plan, const QString &device);
    /// Notes a run that did not act.
    static void logFailure(store::AccountStore &writer, const QString &device, const QString &error);
    /// "New in /Camera → album “Holiday”".
    static QString summaryOf(const domain::FolderRule &rule);

Q_SIGNALS:
    void finished(int count, const QString &error);

private:
    store::AccountStore &m_writer;
    net::ServerConnection m_connection;
    bool m_running = false;
};

} // namespace ncp::core
