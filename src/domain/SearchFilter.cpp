// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/SearchSuggestions.swift (`SearchFilter`).

#include "SearchFilter.h"

#include <QCoreApplication>
#include <QHash>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain {

static const QHash<SearchFilter::Kind, QString> &kindNames()
{
    using K = SearchFilter::Kind;
    static const QHash<K, QString> names{
        {K::Place, u"place"_s},   {K::Person, u"person"_s},       {K::Tag, u"tag"_s},       {K::Album, u"album"_s},
        {K::DateRange, u"date"_s}, {K::Text, u"text"_s},          {K::Favorites, u"favorites"_s},
        {K::Videos, u"videos"_s}, {K::Photos, u"photos"_s},       {K::Label, u"label"_s},   {K::Rating, u"rating"_s},
        {K::FileType, u"type"_s},
    };
    return names;
}

QString SearchFilter::kindName() const
{
    return kindNames().value(kind);
}

QString SearchFilter::id() const
{
    switch (kind) {
    case Kind::Place: return u"place:"_s + name;
    case Kind::Person: return u"person:"_s + name;
    case Kind::Tag: return u"tag:"_s + QString::number(number);
    case Kind::Album: return u"album:"_s + key;
    case Kind::DateRange: return u"date:"_s + QString::number(qint64(start)) + u'-' + QString::number(qint64(end));
    case Kind::Text: return u"text:"_s + name;
    case Kind::Favorites: return u"favorites"_s;
    case Kind::Videos: return u"videos"_s;
    case Kind::Photos: return u"photos"_s;
    case Kind::Label: return u"label:"_s + name.toLower();
    case Kind::Rating: return u"rating:"_s + QString::number(number);
    case Kind::FileType: return u"type:"_s + name;
    }
    return {};
}

QString SearchFilter::label() const
{
    switch (kind) {
    case Kind::Favorites: return QCoreApplication::translate("SearchFilter", "Favorites");
    case Kind::Videos: return QCoreApplication::translate("SearchFilter", "Videos");
    case Kind::Photos:
        return QCoreApplication::translate("SearchFilter", "Photos", "A search filter chip: still photos only, no videos.");
    case Kind::Rating: {
        const QString stars(int(std::clamp<qint64>(number, 1, 5)), QChar(0x2605));
        return number >= 5 ? stars
                           : QCoreApplication::translate("SearchFilter", "%1 or more",
                                                         "A search filter chip: photos rated with at least this many stars, e.g. ★★★ or more.")
                                 .arg(stars);
    }
    case Kind::FileType: return FileTypes::display(name);
    default: return name;
    }
}

QJsonObject SearchFilter::toJson() const
{
    QJsonObject json{{u"kind"_s, kindName()}};
    if (!name.isEmpty())
        json[u"name"_s] = name;
    if (!key.isEmpty())
        json[u"key"_s] = key;
    if (kind == Kind::Tag || kind == Kind::Rating)
        json[u"number"_s] = number;
    if (kind == Kind::DateRange) {
        json[u"start"_s] = start;
        json[u"end"_s] = end;
    }
    return json;
}

std::optional<SearchFilter> SearchFilter::fromJson(const QJsonObject &json)
{
    const QString kindText = json[u"kind"].toString();
    const auto found = kindNames().key(kindText, Kind::Text);
    if (kindNames().value(found) != kindText)
        return std::nullopt;
    SearchFilter filter;
    filter.kind = found;
    filter.name = json[u"name"].toString();
    filter.key = json[u"key"].toString();
    filter.number = json[u"number"].toInteger();
    filter.start = json[u"start"].toDouble();
    filter.end = json[u"end"].toDouble();
    if (filter.kind == Kind::DateRange && filter.end <= filter.start)
        return std::nullopt;
    return filter;
}

QJsonArray SearchFilter::toJson(const QList<SearchFilter> &filters)
{
    QJsonArray array;
    for (const auto &filter : filters)
        array.append(filter.toJson());
    return array;
}

QList<SearchFilter> SearchFilter::listFromJson(const QJsonArray &array)
{
    QList<SearchFilter> result;
    for (const auto &value : array) {
        if (const auto filter = fromJson(value.toObject()))
            result.append(*filter);
    }
    return result;
}

namespace FileTypes {

QStringList all()
{
    return {u"raw"_s, u"heic"_s, u"jpeg"_s, u"png"_s, u"gif"_s, u"webp"_s, u"tiff"_s};
}

std::optional<QString> fromWord(const QString &word)
{
    static const QHash<QString, QString> words{
        {u"raw"_s, u"raw"_s},   {u"dng"_s, u"raw"_s},   {u"heic"_s, u"heic"_s}, {u"heif"_s, u"heic"_s},
        {u"jpeg"_s, u"jpeg"_s}, {u"jpg"_s, u"jpeg"_s},  {u"png"_s, u"png"_s},   {u"gif"_s, u"gif"_s},
        {u"gifs"_s, u"gif"_s},  {u"webp"_s, u"webp"_s}, {u"tiff"_s, u"tiff"_s}, {u"tif"_s, u"tiff"_s},
    };
    const auto it = words.constFind(word.toLower());
    if (it == words.constEnd())
        return std::nullopt;
    return *it;
}

QString display(const QString &type)
{
    return type.toUpper();
}

} // namespace FileTypes

} // namespace ncp::domain
