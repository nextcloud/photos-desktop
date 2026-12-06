// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Which queued operations the outbox may send now (SPEC §4.2, Apple §5.4.5): up to 5 at the same time, never two
// for the same file, and an operation waits for every operation queued before it for its file — also for one that is
// not due yet (backing off after a 423). Album operations are ordered by album as well: adding to or removing from an
// album waits for its creation, rename, update or deletion queued before; those wait for everything queued before
// them for that album. Pure, for unit tests. Ported from photos-apple: PhotosStore/Sync/Outbox.swift (readyOperations).

#pragma once

#include "model/Model.h"

#include <QList>
#include <QSet>
#include <QStringList>

namespace ncp::store::OutboxScheduler {

inline constexpr int maxConcurrent = 5;
/// A locked file (423) is given up after this many answers.
inline constexpr int maxLockedAttempts = 8;
/// An operation the server keeps answering with an error of its own (HTTP 5xx other than 503 maintenance) is given up
/// after this many such answers, or once they have gone on for `maxServerErrorSeconds` (and were at least
/// `minServerErrorAttempts`). With the queue's back-off (2 s doubling up to an hour) 20 answers in a row take about ten
/// hours; an operation that fails while others get through is tried more often and is given up sooner. Being offline,
/// timeouts and a server in maintenance mode never count: those operations wait for as long as it takes.
inline constexpr int maxServerErrorAttempts = 20;
inline constexpr int minServerErrorAttempts = 3;
inline constexpr double maxServerErrorSeconds = 24 * 3600.0;

/// Whether an operation that got its `serverErrors`-th 5xx answer now is given up; `since` is when the first one came.
constexpr bool givesUpAfterServerErrors(int serverErrors, double since, double now)
{
    return serverErrors >= maxServerErrorAttempts ||
           (serverErrors >= minServerErrorAttempts && now - since >= maxServerErrorSeconds);
}

struct Entry
{
    qint64 id = 0;
    /// 0 for operations that are not about one file.
    FileId fileId = 0;
    /// Albums the operation touches (a rename: the old and the new id).
    QStringList albums;
    /// Creates, renames, updates or deletes an album (as opposed to adding or removing a file).
    bool albumStructural = false;
    /// `nextAttemptAt` has passed (or was never set).
    bool due = true;
};

/// The ids to start now, oldest first. `pending` holds every pending operation in id order, including the ones in
/// flight (`running`); at most `maxConcurrent - running.size()` are returned.
QList<qint64> pick(const QList<Entry> &pending, const QSet<qint64> &running, int maxConcurrent = OutboxScheduler::maxConcurrent);

} // namespace ncp::store::OutboxScheduler
