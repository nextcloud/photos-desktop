// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The index queries of the ambient features (SPEC-2026-11-27 §8.8, Apple §16.8): the still photos of a source (album,
// person, memory, favourites, library) and the photo of the day's candidates and choice. For worker threads with a
// reader connection. (Were in `src/ui/AmbientQueries`; the history and the caption stayed there.)

#pragma once

#include "AccountStore.h"
#include "domain/PhotoOfDay.h"

#include <QSet>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::store::Ambient {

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
std::vector<Photo> photos(AccountStore &store, const QString &source, const QString &key, int limit = 500);

/// The photo of the day for the day `now` is in, given the photos shown on earlier days.
struct DailyPhoto
{
    domain::PhotoOfDayChoice choice;
    Photo photo;
};
std::optional<DailyPhoto> photoOfDay(AccountStore &store, double now, const QSet<FileId> &recentlyShown);

/// The file ids among `ids` that have a blurhash in the index.
QSet<FileId> idsWithBlurhash(Database &db, const QList<FileId> &ids);

} // namespace ncp::store::Ambient
