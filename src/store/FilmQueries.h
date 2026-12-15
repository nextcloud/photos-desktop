// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the films read from the index (SPEC-2026-11-27 §7.1, Apple §15.1, §16.6): the shots of a memory film with
// Recognize's face boxes, a person's faces across time for "through the years", and the rows of the year in review.
// For worker threads with a reader connection. (These were statements inside the view models in `src/ui`.)

#pragma once

#include "AccountStore.h"
#include "domain/FilmPlan.h"
#include "domain/FilmYearReview.h"
#include "domain/Memories.h"

#include <QHash>
#include <QRectF>

#include <functional>
#include <optional>
#include <vector>

namespace ncp::store {

/// What a film needs of a shot's file to show it (the plan itself only has `domain::FilmShot`).
struct FilmShotSource
{
    qint64 fileId = 0;
    QString etag;
    QString mimeType;
    QString name;
    bool hasPreview = true;
    qint64 livePeer = 0;
    int width = 0;
    int height = 0;
    double date = 0;
    QString place;
    /// Through the years: the person's face box (0…1).
    std::optional<domain::FilmCrop> face;
};

namespace FilmQueries {

/// Recognize's face box as stored (`[x, y, width, height]`, 0…1).
std::optional<domain::FilmCrop> boxFromJson(const QString &json);

struct MemoryShots
{
    /// In the order taken, one source per shot.
    std::vector<domain::FilmShot> shots;
    std::vector<FilmShotSource> sources;
    /// Recognize's face boxes per file: where the camera should look.
    QHash<qint64, std::vector<domain::FilmCrop>> faces;
};
/// The shots of a memory, in the order taken; archived items are left out (also when archived after the memory was
/// computed), and so are a Live Photo's hidden video halves. A video becomes a clip when `canPlayVideo(mimeType,
/// name)` says the platform plays it, else a still of its preview.
MemoryShots memoryShots(Database &db, const QList<qint64> &ids,
                        const std::function<bool(const QString &mimeType, const QString &name)> &canPlayVideo);

/// Through the years: per period the best photo of `person` whose face can be lined up (a box wide enough to
/// estimate the eyes from, and a known pixel size), oldest first.
std::vector<FilmShotSource> throughTheYearsFaces(Database &db, const QString &person);

struct YearReviewRows
{
    struct Preview
    {
        QString etag;
        QString mimeType;
        bool hasPreview = true;
    };
    /// Every visible item, with the named people in it.
    std::vector<domain::YearReviewItem> items;
    std::vector<domain::MemoryItem> memoryItems;
    QHash<qint64, Preview> previews;
};
YearReviewRows yearReviewRows(Database &db);

struct FilmPerson
{
    QString name;
    int count = 0;
    /// 0 when the person has no cover.
    qint64 coverFileId = 0;
    /// Empty when unknown.
    QRectF coverBox;
};
/// Named people with at least `minimumPhotos` photos, most photographed first, at most `limit` (Recognize's unnamed
/// clusters are named by a number and left out).
std::vector<FilmPerson> namedPeople(Database &db, int minimumPhotos = 6, int limit = 12);

} // namespace FilmQueries

} // namespace ncp::store
