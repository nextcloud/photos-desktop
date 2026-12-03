// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Family library (Apple §16.7.2, Apple §16.7.2): finds the user's own photos that belong in the shared family folder —
// photos the chosen family members are in, and photos taken on a day and at a place the family folder already has
// photos of (an event the family shared). Nothing is ever moved without the user's confirmation; what the user moved,
// copied or dismissed is never suggested again.
// Ported from photos-apple: PhotosDomain/FamilySuggestions.swift.

#pragma once

#include "DateText.h"
#include "GlobeGeo.h"
#include "model/Model.h"

#include <QSet>
#include <QStringList>

#include <optional>
#include <vector>

namespace ncp::domain {

/// A photo of the family folder, as far as suggestions need it: when and where it was taken.
struct FamilyFolderMoment
{
    /// Unix seconds.
    double timestamp = 0;
    std::optional<GeoCoordinate> coordinate;
    QString place;

    static FamilyFolderMoment of(const MediaItem &item);
};

/// A group of the user's own photos that could go into the family folder.
struct FamilySuggestion
{
    enum class Reason {
        /// Family members are in them (Recognize); `date` is the start of the month they were taken in.
        People,
        /// Taken on a day the family folder has photos from, at the same place; `date` is that day's start.
        SharedDay
    };
    Reason reason = Reason::People;
    QDateTime date;
    /// People: the members' names (sorted). SharedDay: empty.
    QStringList names;
    /// SharedDay: the place's name when one matched.
    QString place;
    /// Newest first.
    QList<qint64> fileIds;

    QString id() const;
};

struct FamilyCandidate
{
    MediaItem item;
    QSet<QString> people;
};

namespace FamilySuggestions {
/// How far apart two photos of the same day may be taken to count as the same event (metres).
constexpr double sameEventDistance = 2000;
/// At most this many photos in one suggestion; the rest come in the next one.
constexpr int maximumPerSuggestion = 200;

/// `candidates`: the user's own photos and videos (not in the family folder, not archived, no Live Photo motion parts),
/// each with the named people in it. Newest suggestions first.
std::vector<FamilySuggestion> suggestions(const std::vector<FamilyCandidate> &candidates, const QSet<QString> &members,
                                          const std::vector<FamilyFolderMoment> &folder, const QSet<qint64> &decided,
                                          const CalendarContext &calendar = {});
/// Whether a photo was taken where the family folder's photos of that day were (within `sameEventDistance` or in the
/// same named place); the place's name when it matches. A photo without a location never matches by day alone.
struct SharedPlace
{
    QString name;
};
std::optional<SharedPlace> sharedPlace(const MediaItem &item, const std::vector<FamilyFolderMoment> &moments);
} // namespace FamilySuggestions

} // namespace ncp::domain
