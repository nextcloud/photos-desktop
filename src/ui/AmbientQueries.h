// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The index queries of the ambient features (SPEC-2026-11-27 §8.8, Apple §16.8): the still photos of a source (album,
// person, memory, favourites, library), the candidates of the photo of the day, and its choice with a 60-day history.
// For worker threads (each has its own read-only connection).

#pragma once

#include "domain/PhotoOfDay.h"
#include "model/Model.h"
#include "store/AccountStore.h"

#include <QSet>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::ui::AmbientQueries {

/// A read-only connection to the account database for the calling thread.
store::AccountStore &reader(const QString &databasePath);

/// A still photo as the ambient features need it.
struct Photo
{
    FileId fileId = 0;
    QString etag;
    QString mimeType;
    int width = 0;
    int height = 0;
    bool isFavorite = false;
    bool hasPreview = true;
    /// DAV path of collection children that are not in the user's files.
    QString collectionPath;
};

/// Still photos of a source, in its order: no videos, no Live Photo videos, nothing archived; at most `limit`.
/// `source`: "favorites", "album" (`key` = album id), "person" (`key` = name), "memory" (`key` = memory id; On this
/// day when it is not found), "library" (newest first), "ids" (`key` = comma-separated file ids).
std::vector<Photo> photos(store::AccountStore &store, const QString &source, const QString &key, int limit = 500);

/// The photo of the day for the day `now` is in, given the photos shown on earlier days.
struct DailyPhoto
{
    domain::PhotoOfDayChoice choice;
    Photo photo;
};
std::optional<DailyPhoto> photoOfDay(store::AccountStore &store, double now, const QSet<FileId> &recentlyShown);

/// The 60-day history of photos of the day (per account, in QSettings), without `today`'s entry (so the choice of a
/// day stays the same however often it is computed).
QSet<FileId> recentlyShown(const QString &accountId, qint64 today);
/// Records the choice of `today` and drops entries older than the repeat window.
void remember(const QString &accountId, qint64 today, FileId fileId);

/// The caption: "On this day 3 years ago · Lisbon", "This week 2 years ago", "From your favourites · June 2019".
QString caption(const domain::PhotoOfDayChoice &choice);

} // namespace ncp::ui::AmbientQueries
