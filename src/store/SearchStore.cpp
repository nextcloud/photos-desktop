// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SearchStore.h"
#include "OrganizeStore.h" // organize

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QUuid>

using namespace Qt::StringLiterals;
using ncp::domain::SearchFilter;

namespace ncp::store::Discover {

namespace {

const QString gridColumns =
    u"m.fileId, coalesce(m.capturedAt, m.modifiedAt), m.etag, m.mimeType, m.width, m.height, m.duration, m.kind, "
    u"m.isFavorite, m.livePhotoPeer IS NOT NULL AND m.kind = 'image', m.hasPreview"_s;

GridItem readGrid(const Statement &s)
{
    GridItem item;
    item.fileId = s.int64(0);
    item.timestamp = s.real(1);
    item.etag = s.text(2);
    item.mimeType = s.text(3);
    item.width = s.integer(4);
    item.height = s.integer(5);
    item.duration = float(s.real(6));
    item.isVideo = s.text(7) == u"video";
    item.isFavorite = s.boolean(8);
    item.isLivePhoto = s.boolean(9);
    item.hasPreview = s.boolean(10);
    return item;
}

/// The condition of one file type.
QString fileTypeCondition(const QString &type, QList<SqlValue> &args)
{
    if (type == u"raw") {
        QStringList parts{u"m.mimeType IN ('image/x-dcraw', 'image/x-adobe-dng')"_s};
        for (const auto &extension : {u"dng"_s, u"cr2"_s, u"cr3"_s, u"nef"_s, u"arw"_s, u"raf"_s, u"orf"_s, u"rw2"_s}) {
            parts << u"lower(m.name) LIKE ?"_s;
            args << u"%."_s + extension;
        }
        return u'(' + parts.join(u" OR "_s) + u')';
    }
    static const QHash<QString, QStringList> mimes{
        {u"heic"_s, {u"image/heic"_s, u"image/heif"_s}}, {u"jpeg"_s, {u"image/jpeg"_s}}, {u"png"_s, {u"image/png"_s}},
        {u"gif"_s, {u"image/gif"_s}},                    {u"webp"_s, {u"image/webp"_s}}, {u"tiff"_s, {u"image/tiff"_s}},
    };
    const auto list = mimes.value(type);
    if (list.isEmpty())
        return u"0"_s;
    for (const auto &mime : list)
        args << mime;
    return u"m.mimeType IN ("_s + placeholders(list.size()) + u')';
}

/// Free text (and labels): trigram FTS for terms of three letters or more, LIKE for shorter ones (as the plain search).
void addTextConditions(const QString &text, QStringList &conditions, QList<SqlValue> &args)
{
    const auto terms = text.simplified().split(u' ', Qt::SkipEmptyParts);
    QStringList quoted;
    for (auto term : terms) {
        if (term.size() >= 3) {
            quoted << u'"' + term.replace(u"\""_s, u"\"\""_s) + u'"';
        } else {
            conditions << u"(m.name LIKE ? OR m.place LIKE ?)"_s;
            args << u'%' + term + u'%' << u'%' + term + u'%';
        }
    }
    if (!quoted.isEmpty()) {
        conditions << u"m.fileId IN (SELECT rowid FROM searchIndex WHERE searchIndex MATCH ?)"_s;
        args << quoted.join(u" AND "_s);
    }
}

} // namespace

QSet<QString> searchTables()
{
    QSet<QString> tables{u"media"_s, u"albumItem"_s, u"placeItem"_s, u"personItem"_s, u"tagItem"_s};
    return tables + Organize::ruleTables(); // organize: rule albums use the query source too
}

std::vector<GridItem> searchItems(Database &db, const QString &json)
{
    // organize: a smart album made with the rule builder.
    if (domain::SmartRule::isRuleJson(json))
        return Organize::ruleItems(db, domain::SmartRule::fromJsonString(json));
    return searchItems(db, SearchFilter::listFromJson(QJsonDocument::fromJson(json.toUtf8()).array()));
}

std::vector<GridItem> searchItems(Database &db, const QList<SearchFilter> &filters)
{
    using K = SearchFilter::Kind;
    QStringList conditions{u"m.isLivePhotoVideo = 0"_s, u"m.isArchived = 0"_s};
    QList<SqlValue> args;
    QStringList places, people, albums, kinds, fileTypes, texts;
    QList<qint64> tags;
    QList<std::pair<double, double>> dates;
    bool favorites = false;
    for (const auto &filter : filters) {
        switch (filter.kind) {
        case K::Place: places << filter.name; break;
        case K::Person: people << filter.name; break;
        case K::Tag: tags << filter.number; break;
        case K::Album: albums << filter.key; break;
        case K::DateRange: dates.append({filter.start, filter.end}); break;
        case K::Favorites: favorites = true; break;
        case K::Videos: kinds << u"video"_s; break;
        case K::Photos: kinds << u"image"_s; break;
        case K::FileType: fileTypes << filter.name; break;
        case K::Text:
        case K::Label: texts << filter.name; break;
        // Ratings need the culling tags (Apple §15.2), which the index does not hold yet.
        case K::Rating: break;
        }
    }
    auto inList = [&](const QStringList &values) {
        for (const auto &value : values)
            args << value;
        return placeholders(values.size());
    };
    if (!places.isEmpty()) {
        const QString first = inList(places);
        const QString second = inList(places);
        conditions << u"(m.place IN ("_s + first + u") OR m.fileId IN (SELECT fileId FROM placeItem WHERE place IN ("_s + second +
                          u")))"_s;
    }
    if (!people.isEmpty())
        conditions << u"m.fileId IN (SELECT fileId FROM personItem WHERE person IN ("_s + inList(people) + u"))"_s;
    if (!tags.isEmpty())
        conditions << u"m.fileId IN (SELECT fileId FROM tagItem WHERE tagId IN ("_s + idList(tags) + u"))"_s;
    if (!albums.isEmpty())
        conditions << u"m.fileId IN (SELECT fileId FROM albumItem WHERE albumId IN ("_s + inList(albums) + u"))"_s;
    if (!dates.isEmpty()) {
        QStringList ranges;
        for (const auto &[start, end] : dates) {
            ranges << u"(coalesce(m.capturedAt, m.modifiedAt) >= ? AND coalesce(m.capturedAt, m.modifiedAt) < ?)"_s;
            args << start << end;
        }
        conditions << u'(' + ranges.join(u" OR "_s) + u')';
    }
    if (favorites)
        conditions << u"m.isFavorite = 1"_s;
    if (!kinds.isEmpty())
        conditions << u"m.kind IN ("_s + inList(kinds) + u')';
    if (!fileTypes.isEmpty()) {
        QStringList parts;
        for (const auto &type : fileTypes)
            parts << fileTypeCondition(type, args);
        conditions << u'(' + parts.join(u" OR "_s) + u')';
    }
    for (const auto &text : texts)
        addTextConditions(text, conditions, args);

    auto statement = db.prepare(u"SELECT "_s + gridColumns + u" FROM media m WHERE "_s + conditions.join(u" AND "_s) +
                                u" ORDER BY coalesce(m.capturedAt, m.modifiedAt) DESC, m.fileId DESC"_s);
    statement.bindAll(args);
    std::vector<GridItem> result;
    while (statement.step())
        result.push_back(readGrid(statement));
    return result;
}

domain::SearchVocabulary vocabulary(Database &db)
{
    domain::SearchVocabulary v;
    QSet<QString> seen;
    {
        auto s = db.prepare(u"SELECT place, count(*) AS c FROM media WHERE place IS NOT NULL AND place != '' AND isArchived = 0 "
                            u"AND isLivePhotoVideo = 0 GROUP BY place ORDER BY c DESC, place LIMIT 5000"_s);
        while (s.step()) {
            const QString name = s.text(0);
            if (!seen.contains(name)) {
                seen.insert(name);
                v.places << name;
            }
        }
    }
    {
        auto s = db.prepare(u"SELECT name FROM place ORDER BY itemCount DESC, name"_s);
        while (s.step()) {
            const QString name = s.text(0);
            if (!seen.contains(name)) {
                seen.insert(name);
                v.places << name;
            }
        }
    }
    {
        auto s = db.prepare(u"SELECT name FROM person ORDER BY itemCount DESC, name"_s);
        while (s.step())
            v.people << s.text(0);
    }
    {
        auto s = db.prepare(u"SELECT id, name FROM tag WHERE isUserVisible = 1 ORDER BY itemCount DESC, name"_s);
        while (s.step())
            v.tags.append({s.int64(0), s.text(1)});
    }
    {
        auto s = db.prepare(u"SELECT id, title FROM album ORDER BY coalesce(lastModified, 0) DESC, title"_s);
        while (s.step())
            v.albums.append({s.text(0), s.text(1)});
    }
    return v;
}

std::vector<domain::MemoryItem> memoryItems(Database &db)
{
    std::vector<domain::MemoryItem> result;
    auto s = db.prepare(u"SELECT fileId, coalesce(capturedAt, modifiedAt), isFavorite, place FROM media "
                        u"WHERE isLivePhotoVideo = 0 AND isArchived = 0"_s);
    while (s.step())
        result.push_back({s.int64(0), s.real(1), s.boolean(2), s.text(3)});
    return result;
}

QList<std::pair<int, int>> years(Database &db)
{
    QList<std::pair<int, int>> result;
    auto s = db.prepare(u"SELECT CAST(strftime('%Y', coalesce(capturedAt, modifiedAt), 'unixepoch', 'localtime') AS INTEGER) AS y, "
                        u"count(*) FROM media WHERE isLivePhotoVideo = 0 AND isArchived = 0 GROUP BY y ORDER BY y DESC"_s);
    while (s.step()) {
        if (s.integer(0) > 0)
            result.append({s.integer(0), s.integer(1)});
    }
    return result;
}

void createSmartAlbumTable(Database &db)
{
    db.exec(u"CREATE TABLE IF NOT EXISTS smartAlbum (id TEXT PRIMARY KEY, name TEXT NOT NULL, filters TEXT NOT NULL, "
            u"createdAt REAL NOT NULL)"_s);
}

static SmartAlbum readSmartAlbum(const Statement &s)
{
    return SmartAlbum{s.text(0), s.text(1), SearchFilter::listFromJson(QJsonDocument::fromJson(s.text(2).toUtf8()).array()),
                      s.real(3), s.text(4)};
}

std::vector<SmartAlbum> smartAlbums(Database &db)
{
    std::vector<SmartAlbum> result;
    auto s = db.prepare(u"SELECT id, name, filters, createdAt, rules FROM smartAlbum ORDER BY name COLLATE NOCASE"_s);
    while (s.step())
        result.push_back(readSmartAlbum(s));
    return result;
}

std::optional<SmartAlbum> smartAlbum(Database &db, const QString &id)
{
    auto s = db.prepare(u"SELECT id, name, filters, createdAt, rules FROM smartAlbum WHERE id = ?"_s);
    s.bind(1, id);
    if (!s.step())
        return std::nullopt;
    return readSmartAlbum(s);
}

QString addSmartAlbum(Database &db, const QString &name, const QList<SearchFilter> &filters)
{
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString json = QString::fromUtf8(QJsonDocument(SearchFilter::toJson(filters)).toJson(QJsonDocument::Compact));
    db.run(u"INSERT INTO smartAlbum(id, name, filters, createdAt) VALUES (?, ?, ?, ?)"_s,
           {id, name, json, double(QDateTime::currentSecsSinceEpoch())});
    return id;
}

void renameSmartAlbum(Database &db, const QString &id, const QString &name)
{
    db.run(u"UPDATE smartAlbum SET name = ? WHERE id = ?"_s, {name, id});
}

void removeSmartAlbum(Database &db, const QString &id)
{
    db.run(u"DELETE FROM smartAlbum WHERE id = ?"_s, {id});
}

} // namespace ncp::store::Discover
