// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Search suggestions and searches typed in words, read into filter chips on the device without a language model
// (SPEC §7.7, SPEC-2026-11-27 §9, Apple §16.2; Apple SR-1, §16.2): "videos of Anna at the beach last summer" → Videos ·
// Anna · beach · Summer 2026. Ported from photos-apple: PhotosDomain/NaturalSearch.swift, SearchSuggestions.swift
// (cameras and lenses left out: the desktop index has no camera data; file types added).

#pragma once

#include "SearchDates.h"
#include "SearchFilter.h"

#include <QSet>

namespace ncp::domain {

/// The names the library knows.
struct SearchVocabulary
{
    struct Tag
    {
        qint64 id = 0;
        QString name;
    };
    struct Album
    {
        QString id;
        QString title;
    };
    QStringList places;
    QStringList people;
    QList<Tag> tags;
    QList<Album> albums;
    /// Things photos show, lower case English ("dog", "beach").
    QStringList labels;
};

namespace NaturalSearch {

struct Interpretation
{
    QList<SearchFilter> filters;
    /// Whether anything more than free text was understood.
    bool isStructured() const;
    /// The free text that is left, if any.
    std::optional<QString> text() const;
};

/// Words that only join the others.
const QSet<QString> &fillers();
/// Things photos often show, so that a typed one becomes a "shows" chip.
const QSet<QString> &commonLabels();

/// Reads `query` from left to right; at each word the longest of: a date, a rating, a media kind or favourites, a file
/// type, a name the library knows (person, place, tag, album next to the word "album"), a filler word (dropped), a
/// label; the rest becomes one free-text chip.
Interpretation interpret(const QString &query, const SearchVocabulary &vocabulary,
                         const SearchDates::Context &context = SearchDates::Context());

/// The words of the query as typed, without the punctuation around them.
QStringList tokens(const QString &query);
QString singular(const QString &word);
QString withoutPossessive(const QString &word);

} // namespace NaturalSearch

namespace SearchSuggestions {
constexpr int perGroup = 6;
/// Prefix matches first, then substring matches, at most 6 (case and diacritics ignored).
QStringList matches(const QStringList &names, const QString &query);
/// "2023" → that year; "jun 2023" / "june" → months (without a year: the last 3 years in which that month started).
QList<SearchFilter> dateFilters(const QString &query, const SearchDates::Context &context);
/// Suggestion chips for the typed text: dates, places, people, tags, albums, kinds and file types, then the text.
QList<SearchFilter> suggestions(const QString &query, const SearchVocabulary &vocabulary,
                                const SearchDates::Context &context = SearchDates::Context());
} // namespace SearchSuggestions

} // namespace ncp::domain
