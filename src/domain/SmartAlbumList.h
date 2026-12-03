// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: smart albums shared by all the user's devices and apps (Apple §16.4, Apple §16.4.1): one JSON file in
// the user's files, `/.nextcloud-photos/smart-albums.json`, the Apple app's `SyncedList<SmartAlbumDefinition>`:
//
//     {"version": 1, "items": [{"id": "…", "name": "Lisbon", "rule": {"all": […]}, "sort": "newestFirst",
//                               "limit": 50, "modifiedAt": 1764000000.5, "deleted": true}]}
//
// Merged record by record: the newer `modifiedAt` wins, deletions are tombstones (dropped after 90 days), ties go to
// the record whose sorted-keys JSON sorts first, so every device ends with the same list. Each record is kept as it
// was read (`json`), so fields and conditions this version does not know are written back unchanged; only a record
// the user changed here is rewritten. Pure; `core::SmartAlbumSync` reads and writes the file with If-Match.
// Ported from photos-apple: PhotosDomain/Organize/SyncedList.swift, PhotosModel/Organize/SmartRules.swift
// (SmartAlbumDefinition).

#pragma once

#include "SmartRule.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain {

struct SmartAlbumRecord
{
    QString id;
    QString name;
    /// The rule as written (`{"all": […]}`, …): kept whole, conditions of newer versions included.
    QJsonObject rule;
    bool newestFirst = true;
    /// At most this many photos; 0 for all (no `limit` key).
    int limit = 0;
    /// Unix seconds (fractions allowed).
    double modifiedAt = 0;
    bool deleted = false;
    /// The record as read; unknown keys survive a rewrite.
    QJsonObject extra;

    QJsonObject toJson() const;
    /// Nothing without an `id` (Apple cannot decode such a record either).
    static std::optional<SmartAlbumRecord> fromJson(const QJsonObject &json);
    /// This app's form of the rule (`SmartRule`, with order and limit).
    SmartRule smartRule() const;
    /// A record of `rule` (its order and limit too).
    void setSmartRule(const SmartRule &rule);
    bool operator==(const SmartAlbumRecord &other) const { return toJson() == other.toJson(); }
};

struct SmartAlbumList
{
    static constexpr int currentVersion = 1;
    /// Tombstones older than this are dropped when merging: every device has seen them by then.
    static constexpr double tombstoneLifetime = 90 * 86'400.0;
    static inline const QString path = QStringLiteral("/.nextcloud-photos/smart-albums.json");

    int version = currentVersion;
    std::vector<SmartAlbumRecord> records;

    /// Nothing when the data is not a JSON object (a broken file is not overwritten); records that cannot be read are
    /// skipped.
    static std::optional<SmartAlbumList> decode(const QByteArray &data);
    /// Pretty-printed with sorted keys, as the Apple app writes it.
    QByteArray encode() const;
    QJsonObject toJson() const;
    /// The records that are not deleted.
    std::vector<SmartAlbumRecord> live() const;
    const SmartAlbumRecord *find(const QString &id) const;

    /// Both lists in one: per id the newer record; the order of this list, then the other's new records.
    SmartAlbumList merged(const SmartAlbumList &other, double now) const;
    static const SmartAlbumRecord &winner(const SmartAlbumRecord &a, const SmartAlbumRecord &b);
    /// Adds or replaces a record, stamping it now (always newer than the version it replaces).
    void upsert(SmartAlbumRecord record, double now);
    /// Replaces a record by a tombstone.
    void remove(const QString &id, double now);
    /// A change always gets a newer stamp than the version it changes, even when this computer's clock is behind.
    static double stamp(std::optional<double> previous, double now);

    bool operator==(const SmartAlbumList &other) const { return toJson() == other.toJson(); }
};

/// A smart album as this device keeps it (the `smartAlbum` table): its rule as `SmartRule` JSON (a saved search's
/// chips already turned into their rule).
struct SmartAlbumRow
{
    QString id;
    QString name;
    QString rule;
};

namespace SmartAlbumSyncing {
/// The shared list brought up to date with this device's albums: a row that is new or differs from its record (name,
/// rule, order, limit) is stamped now; a record whose row is gone becomes a tombstone. `known` is the list as last
/// merged with the server.
SmartAlbumList reconcile(const SmartAlbumList &known, const std::vector<SmartAlbumRow> &rows, double now);
/// Whether a row shows what a record says.
bool matches(const SmartAlbumRow &row, const SmartAlbumRecord &record);
/// What this device has to change after a merge: rows to add or update (live records that differ) and ids to delete.
struct Changes
{
    std::vector<SmartAlbumRecord> upserts;
    QStringList removals;
    bool isEmpty() const { return upserts.empty() && removals.isEmpty(); }
};
Changes changes(const SmartAlbumList &merged, const std::vector<SmartAlbumRow> &rows);
} // namespace SmartAlbumSyncing

} // namespace ncp::domain
