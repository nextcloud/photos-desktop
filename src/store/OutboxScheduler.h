// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Which queued operations the outbox may send now (SPEC §4.3.5, Apple §5.4.5): up to 5 at the same time, never two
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
