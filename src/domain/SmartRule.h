// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Rules of the smart album builder (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.1): conditions combined with All, Any
// or None, each one can be negated ("is not"); a group of conditions with its own All/Any gives a second level (what a
// search with two chips of one kind becomes). Conditions: person, place (name or country code), tag, album, favourite,
// media type (photo, video, Live Photo, screenshot, RAW), date range, taken in the last n days, older than n days,
// folder (and below), file name, any text, camera (make, model or the camera's name contains the text) and lens
// (create-finish), matched against the EXIF Insights reads from the server. The JSON form is Apple's, so other
// clients can read it: `{"all":[…]}`, `{"any":[…]}`, `{"not":{…}}`, conditions `{"type":"person","value":"Anna"}`.
// Conditions this version does not know are kept as written and match nothing. Pure; the store turns a rule into SQL.
// Ported from photos-apple: PhotosModel/Organize/SmartRules.swift.

#pragma once

#include "SearchFilter.h"

#include <QJsonObject>
#include <QList>
#include <QString>

namespace ncp::domain {

struct SmartCondition
{
    enum class Type {
        Person,
        Place,
        Tag,
        Album,
        Favorite,
        MediaType,
        DateRange,
        WithinLastDays,
        OlderThanDays,
        Folder,
        Name,
        Text,
        Camera,
        /// create-finish: the lens model contains the text (Apple `lens`).
        Lens,
        /// Children combined with `groupAll` (true: all, false: any).
        Group,
        /// Written by a newer version; kept as `raw`, never matches.
        Unsupported,
    };

    Type type = Type::Place;
    /// Text of a text condition; the media type (`photo`, `video`, `livePhoto`, `screenshot`, `raw`).
    QString value;
    /// Date range in Unix seconds, `end` exclusive.
    double start = 0;
    double end = 0;
    int days = 0;
    bool negated = false;
    QList<SmartCondition> children;
    bool groupAll = false;
    QJsonObject raw;

    /// `person`, `place`, … (the JSON `type`; `group` and `unsupported` for those).
    QString typeName() const;
    static std::optional<Type> typeFromName(const QString &name);
    /// Not filled in yet (an empty text, a range without a start): left out of the rule while the user types.
    bool isIncomplete() const;
    bool needsCamera() const;
    /// What the condition says, e.g. "Place is Lisbon", "Not a video".
    QString label() const;

    QJsonObject toJson() const;
    static SmartCondition fromJson(const QJsonObject &json);
    // Defaulted in the .cpp: `children` holds this type, and GCC checks QList's == before the type is complete.
    bool operator==(const SmartCondition &other) const;
};

struct SmartRule
{
    enum class Match { All, Any, None };
    Match match = Match::All;
    QList<SmartCondition> conditions;
    bool newestFirst = true;
    /// At most this many photos (0: no limit).
    int limit = 0;

    /// The conditions that are complete (what is evaluated).
    QList<SmartCondition> effectiveConditions() const;
    /// No complete condition (an empty All would match every photo; the builder does not save it).
    bool isEmpty() const { return effectiveConditions().isEmpty(); }
    bool needsCamera() const;
    /// "Place is Lisbon · Favourites".
    QString summary() const;

    /// Apple's rule object: `{"all":[…]}`, `{"any":[…]}`, `{"not":{"any":[…]}}`.
    QJsonObject ruleJson() const;
    /// What the device keeps: `{"version":1,"rule":{…},"order":"newest","limit":0}`.
    QJsonObject toJson() const;
    QString toJsonString() const;
    static SmartRule fromJson(const QJsonObject &json);
    static SmartRule fromJsonString(const QString &json);
    /// Whether a stored JSON text is a rule (and not a list of search chips).
    static bool isRuleJson(const QString &json);
    /// The rule of a saved search: AND between kinds, OR within a kind (a group for several chips of one kind).
    static SmartRule fromSearchFilters(const QList<SearchFilter> &filters);

    bool operator==(const SmartRule &) const = default;
};

} // namespace ncp::domain
