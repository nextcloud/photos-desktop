// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A search filter chip (SPEC §7.7, Apple SR-1/SR-2, §16.2): AND between kinds, OR within a kind.
// Ported from photos-apple: PhotosDomain/SearchSuggestions.swift (`SearchFilter`), plus a file-type chip of the desktop.

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>

namespace ncp::domain {

struct SearchFilter
{
    enum class Kind {
        Place,
        Person,
        Tag,
        Album,
        DateRange,
        Text,
        Favorites,
        Videos,
        /// Still photos only, no videos.
        Photos,
        /// Something the photo shows ("beach", "dog"): searched in all indexed text.
        Label,
        /// At least this many stars (1–5).
        Rating,
        /// A file type: "raw", "heic", "jpeg", "png", "gif", "webp", "tiff" (desktop addition).
        FileType,
    };

    Kind kind = Kind::Text;
    /// Place, person, tag name, album title, free text, label word, file type, date label.
    QString name;
    /// Album id.
    QString key;
    /// Tag id or stars.
    qint64 number = 0;
    /// Date range in Unix seconds, `end` exclusive.
    double start = 0;
    double end = 0;

    static SearchFilter place(const QString &name) { return {Kind::Place, name}; }
    static SearchFilter person(const QString &name) { return {Kind::Person, name}; }
    static SearchFilter tag(qint64 id, const QString &name) { return {Kind::Tag, name, {}, id}; }
    static SearchFilter album(const QString &id, const QString &title) { return {Kind::Album, title, id}; }
    static SearchFilter dateRange(double start, double end, const QString &label) { return {Kind::DateRange, label, {}, 0, start, end}; }
    static SearchFilter text(const QString &text) { return {Kind::Text, text}; }
    static SearchFilter favorites() { return {Kind::Favorites}; }
    static SearchFilter videos() { return {Kind::Videos}; }
    static SearchFilter photos() { return {Kind::Photos}; }
    static SearchFilter label(const QString &word) { return {Kind::Label, word}; }
    static SearchFilter rating(int atLeast) { return {Kind::Rating, {}, {}, atLeast}; }
    static SearchFilter fileType(const QString &type) { return {Kind::FileType, type}; }

    /// Stable identity ("place:Lisbon", "date:1546300800-1577836800").
    QString id() const;
    /// What the chip says.
    QString label() const;
    /// Whether it narrows the search by what the photos are (not free text).
    bool isStructured() const { return kind != Kind::Text; }
    /// "place", "date", … (the kind's name in JSON and QML).
    QString kindName() const;

    QJsonObject toJson() const;
    static std::optional<SearchFilter> fromJson(const QJsonObject &json);
    static QJsonArray toJson(const QList<SearchFilter> &filters);
    static QList<SearchFilter> listFromJson(const QJsonArray &array);

    bool operator==(const SearchFilter &) const = default;
};

namespace FileTypes {
/// The file types a chip can name, lower case.
QStringList all();
/// The word for a file type as people type it ("jpg" → "jpeg", "raw" → "raw"), or nothing.
std::optional<QString> fromWord(const QString &word);
/// What the chip shows ("RAW", "HEIC", "JPEG").
QString display(const QString &type);
} // namespace FileTypes

} // namespace ncp::domain
