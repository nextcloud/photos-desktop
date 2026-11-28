// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the importance-aware cache knows per account (SPEC §4.6, Apple §18.2.1–18.2.2): photos looked at in the viewer
// (`recentlyViewed`, with a count since migration 11), albums opened (`cacheAlbumOpened`) and the places a photo is shown
// apart from the grids (`cacheRole`: memory covers, key photos). Album, place and tag covers and people's faces come
// from their own tables. `tiers()` turns all of it into one eviction tier per photo, from a handful of queries.
// Ported from photos-apple: PhotosStore/Queries/CacheImportanceStore.swift.

#pragma once

#include "AccountStore.h"

#include <QDateTime>
#include <QHash>

namespace ncp::store {

class CacheImportanceStore
{
public:
    explicit CacheImportanceStore(Database &db)
        : m_db(db)
    {
    }

    /// The newest this many viewed photos are kept.
    static constexpr int viewedBound = 2000;

    /// Migration 11 (d8-quality).
    static void createTables(Database &db);

    /// A photo the viewer showed (one upsert; only the newest `viewedBound` are kept).
    void noteViewed(FileId fileId, const QDateTime &at = QDateTime::currentDateTimeUtc());
    void noteAlbumOpened(const QString &albumId, const QDateTime &at = QDateTime::currentDateTimeUtc());
    /// The photos that have `role` (a CacheImportance::Role) now; the role is taken from every other photo. Writes only
    /// when the set changed.
    void setRole(int role, const QList<FileId> &fileIds);
    QList<FileId> filesWithRole(int role);
    int viewCount(FileId fileId);

    /// The eviction tier (CacheImportance::tier, 1…4) of every photo that has a reason; the others are tier 0.
    QHash<FileId, quint8> tiers(const QDateTime &now = QDateTime::currentDateTimeUtc());

private:
    Database &m_db;
};

} // namespace ncp::store
