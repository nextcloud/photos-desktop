// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DiscoverStore.h"

#include "domain/Culling.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::store {

bool PersonRow::isNamed() const
{
    // Recognize names a cluster without a title by its numeric id.
    bool numeric = false;
    name.toLongLong(&numeric);
    return !name.isEmpty() && !numeric;
}

// MARK: - Map

DiscoverStore::MapPoints DiscoverStore::mapPoints()
{
    MapPoints result;
    // The same items as the timeline (no Live Photo motion parts, no archive) with a usable coordinate; uses `media_map`.
    auto statement = m_db.prepare(
        u"SELECT fileId, latitude, longitude, coalesce(capturedAt, modifiedAt), etag, mimeType, hasPreview, kind FROM media "
        u"WHERE latitude IS NOT NULL AND longitude IS NOT NULL AND isLivePhotoVideo = 0 AND isArchived = 0 "
        u"AND NOT (latitude = 0 AND longitude = 0)"_s);
    while (statement.step()) {
        const double latitude = statement.real(1);
        const double longitude = statement.real(2);
        if (!domain::isValidCoordinate(latitude, longitude))
            continue;
        // Videos and photos the server has no preview of make poor covers.
        const bool hasPreview = statement.boolean(6) && statement.text(7) == u"image";
        result.points.push_back({latitude, longitude, statement.real(3), statement.int64(0), hasPreview});
        result.etags.append(statement.text(4));
        result.mimeTypes.append(statement.text(5));
    }
    return result;
}

QString DiscoverStore::regionKey(const domain::GeoRegion &region)
{
    // Round-trip precision, so the bounds of a cluster select exactly its members.
    auto n = [](double v) { return QString::number(v, 'g', 17); };
    return n(region.minLatitude) + u',' + n(region.minLongitude) + u',' + n(region.maxLatitude) + u',' +
           n(region.maxLongitude);
}

std::optional<domain::GeoRegion> DiscoverStore::regionFromKey(const QString &key)
{
    const auto parts = key.split(u',');
    if (parts.size() != 4)
        return std::nullopt;
    double values[4];
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        values[i] = parts[i].trimmed().toDouble(&ok);
        if (!ok)
            return std::nullopt;
    }
    return domain::GeoRegion{values[0], values[1], values[2], values[3]};
}

// MARK: - Collection media

void DiscoverStore::upsertCollectionMedia(const std::vector<MediaItem> &items)
{
    if (items.empty())
        return;
    auto statement = m_db.prepare(u"INSERT OR REPLACE INTO collectionMedia(fileId, item) VALUES (?, ?)"_s);
    for (const auto &item : items) {
        statement.reset();
        statement.bindAll({item.fileId, QString::fromUtf8(QJsonDocument(mediaItemToJson(item)).toJson(QJsonDocument::Compact))});
        statement.run();
    }
}

// MARK: - Tags

static void upsertTag(Database &db, const TagRow &tag, bool withCount)
{
    if (withCount) {
        db.run(u"INSERT INTO tag(id, name, isUserVisible, isUserAssignable, canAssign, itemCount, coverFileId, color) "
               u"VALUES (?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET name=excluded.name, "
               u"isUserVisible=excluded.isUserVisible, isUserAssignable=excluded.isUserAssignable, "
               u"canAssign=excluded.canAssign, itemCount=excluded.itemCount, coverFileId=excluded.coverFileId, "
               u"color=excluded.color"_s,
               {tag.id, tag.name, sqlValue(tag.isUserVisible), sqlValue(tag.isUserAssignable), sqlValue(tag.canAssign),
                tag.itemCount, sqlValue(tag.coverFileId), sqlNullable(tag.color)});
    } else {
        db.run(u"INSERT INTO tag(id, name, isUserVisible, isUserAssignable, canAssign, color) VALUES (?,?,?,?,?,?) "
               u"ON CONFLICT(id) DO UPDATE SET name=excluded.name, isUserVisible=excluded.isUserVisible, "
               u"isUserAssignable=excluded.isUserAssignable, canAssign=excluded.canAssign, "
               u"color=coalesce(excluded.color, color)"_s,
               {tag.id, tag.name, sqlValue(tag.isUserVisible), sqlValue(tag.isUserAssignable), sqlValue(tag.canAssign),
                sqlNullable(tag.color)});
    }
}

void DiscoverStore::replaceTagsInUse(const std::vector<TagRow> &tags)
{
    m_db.transaction([&] {
        QList<qint64> listed;
        for (const auto &tag : tags) {
            upsertTag(m_db, tag, true);
            listed.append(tag.id);
        }
        const QString notListed = listed.isEmpty() ? QString() : u" AND id NOT IN ("_s + idList(listed) + u')';
        m_db.exec(u"DELETE FROM tagItem WHERE tagId IN (SELECT id FROM tag WHERE itemCount > 0"_s + notListed + u')');
        m_db.exec(u"UPDATE tag SET itemCount = 0, coverFileId = NULL WHERE itemCount > 0"_s + notListed);
    });
}

void DiscoverStore::mergeTags(const std::vector<TagRow> &tags, bool complete)
{
    m_db.transaction([&] {
        QList<qint64> listed;
        for (const auto &tag : tags) {
            upsertTag(m_db, tag, false);
            listed.append(tag.id);
        }
        if (complete) {
            const QString notListed = listed.isEmpty() ? QString() : u" AND id NOT IN ("_s + idList(listed) + u')';
            m_db.exec(u"DELETE FROM tagItem WHERE tagId IN (SELECT id FROM tag WHERE itemCount = 0"_s + notListed + u')');
            m_db.exec(u"DELETE FROM tag WHERE itemCount = 0"_s + notListed);
        }
    });
}

std::vector<TagRow> DiscoverStore::tags(bool inUseOnly)
{
    std::vector<TagRow> result;
    auto statement = m_db.prepare(
        u"SELECT id, name, isUserVisible, isUserAssignable, canAssign, itemCount, coverFileId, color FROM tag "_s +
        (inUseOnly ? u"WHERE itemCount > 0 "_s : QString()) + u"ORDER BY name COLLATE NOCASE"_s);
    while (statement.step()) {
        TagRow tag;
        tag.id = statement.int64(0);
        tag.name = statement.text(1);
        tag.isUserVisible = statement.boolean(2);
        tag.isUserAssignable = statement.boolean(3);
        tag.canAssign = statement.boolean(4);
        tag.itemCount = statement.integer(5);
        tag.coverFileId = statement.optInt64(6);
        tag.color = statement.text(7);
        result.push_back(std::move(tag));
    }
    return result;
}

QHash<qint64, int> DiscoverStore::storedTagCounts()
{
    QHash<qint64, int> result;
    auto statement = m_db.prepare(u"SELECT id, itemCount FROM tag"_s);
    while (statement.step())
        result.insert(statement.int64(0), statement.integer(1));
    return result;
}

void DiscoverStore::setTagMembers(qint64 tagId, const QSet<FileId> &fileIds, const std::vector<MediaItem> &extraItems)
{
    m_db.transaction([&] {
        upsertCollectionMedia(extraItems);
        m_db.run(u"DELETE FROM tagItem WHERE tagId = ?"_s, {tagId});
        auto statement = m_db.prepare(u"INSERT OR IGNORE INTO tagItem(tagId, fileId) VALUES (?, ?)"_s);
        for (const auto id : fileIds) {
            statement.reset();
            statement.bindAll({tagId, id});
            statement.run();
        }
    });
}

QHash<qint64, int> DiscoverStore::tagUsage(const QList<FileId> &fileIds)
{
    QHash<qint64, int> result;
    for (qsizetype start = 0; start < fileIds.size(); start += 500) {
        auto statement = m_db.prepare(u"SELECT tagId, count(*) FROM tagItem WHERE fileId IN ("_s +
                                      idList(fileIds.mid(start, 500)) + u") GROUP BY tagId"_s);
        while (statement.step())
            result[statement.int64(0)] += statement.integer(1);
    }
    return result;
}

QSet<FileId> DiscoverStore::tagMembersAmong(qint64 tagId, const QList<FileId> &fileIds)
{
    QSet<FileId> result;
    for (qsizetype start = 0; start < fileIds.size(); start += 500) {
        auto statement = m_db.prepare(u"SELECT fileId FROM tagItem WHERE tagId = ? AND fileId IN ("_s +
                                      idList(fileIds.mid(start, 500)) + u')');
        statement.bind(1, tagId);
        while (statement.step())
            result.insert(statement.int64(0));
    }
    return result;
}

QSet<FileId> DiscoverStore::indexedAmong(const QList<FileId> &fileIds)
{
    QSet<FileId> result;
    for (qsizetype start = 0; start < fileIds.size(); start += 500) {
        auto statement = m_db.prepare(u"SELECT fileId FROM media WHERE fileId IN ("_s + idList(fileIds.mid(start, 500)) + u')');
        while (statement.step())
            result.insert(statement.int64(0));
    }
    return result;
}

void DiscoverStore::addTagMember(qint64 tagId, FileId fileId)
{
    if (m_db.run(u"INSERT OR IGNORE INTO tagItem(tagId, fileId) VALUES (?, ?)"_s, {tagId, fileId}) > 0) {
        m_db.run(u"UPDATE tag SET itemCount = itemCount + 1, coverFileId = coalesce(coverFileId, ?) WHERE id = ?"_s,
                 {fileId, tagId});
    }
}

void DiscoverStore::removeTagMember(qint64 tagId, FileId fileId)
{
    if (m_db.run(u"DELETE FROM tagItem WHERE tagId = ? AND fileId = ?"_s, {tagId, fileId}) > 0) {
        m_db.run(u"UPDATE tag SET itemCount = max(0, itemCount - 1), "
                 u"coverFileId = CASE WHEN coverFileId = ? THEN (SELECT fileId FROM tagItem WHERE tagId = ? LIMIT 1) "
                 u"ELSE coverFileId END WHERE id = ?"_s,
                 {fileId, tagId, tagId});
    }
}

// MARK: - People

static QString boxJson(const std::optional<QRectF> &box)
{
    if (!box)
        return {};
    return QString::fromUtf8(QJsonDocument(QJsonArray{box->x(), box->y(), box->width(), box->height()})
                                 .toJson(QJsonDocument::Compact));
}

static std::optional<QRectF> boxFromJson(const QString &json)
{
    const auto array = QJsonDocument::fromJson(json.toUtf8()).array();
    if (array.size() != 4)
        return std::nullopt;
    return QRectF(array[0].toDouble(), array[1].toDouble(), array[2].toDouble(), array[3].toDouble());
}

void DiscoverStore::replacePeople(const std::vector<PersonRow> &people)
{
    m_db.transaction([&] {
        QStringList names;
        auto statement = m_db.prepare(
            u"INSERT INTO person(name, itemCount, coverFileId, coverBox) VALUES (?,?,?,?) ON CONFLICT(name) DO UPDATE "
            u"SET itemCount=excluded.itemCount, coverFileId=excluded.coverFileId, coverBox=excluded.coverBox"_s);
        for (const auto &person : people) {
            names.append(person.name);
            statement.reset();
            statement.bindAll({person.name, person.itemCount, sqlValue(person.coverFileId), sqlNullable(boxJson(person.coverBox))});
            statement.run();
        }
        // Gone people take their members with them (ON DELETE CASCADE needs foreign keys; delete explicitly).
        auto existing = m_db.prepare(u"SELECT name FROM person"_s);
        QStringList gone;
        while (existing.step()) {
            if (!names.contains(existing.text(0)))
                gone.append(existing.text(0));
        }
        for (const auto &name : gone) {
            m_db.run(u"DELETE FROM personItem WHERE person = ?"_s, {name});
            m_db.run(u"DELETE FROM person WHERE name = ?"_s, {name});
        }
    });
}

std::vector<PersonRow> DiscoverStore::people()
{
    std::vector<PersonRow> result;
    auto statement = m_db.prepare(u"SELECT name, itemCount, coverFileId, coverBox FROM person ORDER BY itemCount DESC, name"_s);
    while (statement.step()) {
        PersonRow person;
        person.name = statement.text(0);
        person.itemCount = statement.integer(1);
        person.coverFileId = statement.optInt64(2);
        person.coverBox = boxFromJson(statement.text(3));
        result.push_back(std::move(person));
    }
    return result;
}

QHash<QString, int> DiscoverStore::storedPersonCounts()
{
    QHash<QString, int> result;
    auto statement = m_db.prepare(u"SELECT name, itemCount FROM person"_s);
    while (statement.step())
        result.insert(statement.text(0), statement.integer(1));
    return result;
}

QSet<QString> DiscoverStore::peopleWithoutBoxes()
{
    QSet<QString> result;
    auto statement = m_db.prepare(u"SELECT person FROM personItem GROUP BY person HAVING count(box) = 0"_s);
    while (statement.step())
        result.insert(statement.text(0));
    return result;
}

void DiscoverStore::setPersonMembers(const QString &person, const std::vector<PersonMember> &members,
                                     const std::vector<MediaItem> &extraItems)
{
    m_db.transaction([&] {
        upsertCollectionMedia(extraItems);
        m_db.run(u"DELETE FROM personItem WHERE person = ?"_s, {person});
        auto statement = m_db.prepare(
            u"INSERT OR REPLACE INTO personItem(person, detectionId, fileId, childName, box) VALUES (?, ?, ?, ?, ?)"_s);
        for (const auto &member : members) {
            statement.reset();
            statement.bindAll({person, member.detectionId, member.fileId, member.childName, sqlNullable(boxJson(member.box))});
            statement.run();
        }
    });
}

void DiscoverStore::renamePerson(const QString &from, const QString &to)
{
    m_db.transaction([&] {
        m_db.run(u"UPDATE person SET name = ? WHERE name = ?"_s, {to, from});
        m_db.run(u"UPDATE personItem SET person = ? WHERE person = ?"_s, {to, from});
    });
}

// MARK: - One photo

PhotoMemberships DiscoverStore::memberships(FileId fileId)
{
    PhotoMemberships result;
    // albumItem_file and personItem_file index these by file.
    auto albums = m_db.prepare(u"SELECT a.id, a.title FROM albumItem i JOIN album a ON a.id = i.albumId "
                               u"WHERE i.fileId = ? AND a.kind != ? ORDER BY a.title COLLATE NOCASE, a.id"_s);
    albums.bindAll({fileId, toString(AlbumKind::PublicLink)});
    while (albums.step())
        result.albums.push_back({albums.text(0), albums.text(1)});

    auto people =
        m_db.prepare(u"SELECT DISTINCT person FROM personItem WHERE fileId = ? ORDER BY person COLLATE NOCASE"_s);
    people.bind(1, fileId);
    std::vector<PersonRow> unnamed;
    while (people.step()) {
        PersonRow row;
        row.name = people.text(0);
        (row.isNamed() ? result.people : unnamed).push_back(row);
    }
    // Unnamed clusters by their numeric id ("2" before "17"), not as text.
    std::ranges::stable_sort(unnamed, {}, [](const PersonRow &row) { return row.name.toLongLong(); });
    result.people.insert(result.people.end(), unnamed.begin(), unnamed.end());

    // tagItem is keyed (tagId, fileId): one primary-key probe per tag instead of a scan of every assignment.
    const QStringList culling = domain::CullTags::allNames();
    QList<SqlValue> args{fileId};
    for (const auto &name : culling)
        args << name;
    auto tags = m_db.prepare(u"SELECT t.id, t.name, coalesce(t.color, '') FROM tag t WHERE t.isUserVisible = 1 "
                             u"AND EXISTS (SELECT 1 FROM tagItem i WHERE i.tagId = t.id AND i.fileId = ?) "
                             u"AND t.name COLLATE NOCASE NOT IN ("_s +
                             QStringList(culling.size(), u"?"_s).join(u", "_s) + u") ORDER BY t.name COLLATE NOCASE"_s);
    tags.bindAll(args);
    while (tags.step())
        result.tags.push_back({tags.int64(0), tags.text(1), tags.text(2)});
    return result;
}

// MARK: - Folders

FolderStats DiscoverStore::folderStats(const QString &folder)
{
    QString prefix = folder.endsWith(u'/') ? folder : folder + u'/';
    QString escaped = prefix;
    escaped.replace(u"\\"_s, u"\\\\"_s).replace(u"%"_s, u"\\%"_s).replace(u"_"_s, u"\\_"_s);
    FolderStats stats;
    auto statement = m_db.prepare(
        u"SELECT count(*), (SELECT fileId FROM media WHERE path LIKE ?1 ESCAPE '\\' AND isLivePhotoVideo = 0 "
        u"AND isArchived = 0 AND kind = 'image' ORDER BY coalesce(capturedAt, modifiedAt) DESC LIMIT 1) "
        u"FROM media WHERE path LIKE ?1 ESCAPE '\\' AND isLivePhotoVideo = 0 AND isArchived = 0"_s);
    statement.bind(1, escaped + u'%');
    if (statement.step()) {
        stats.count = statement.integer(0);
        stats.coverFileId = statement.optInt64(1);
    }
    if (stats.coverFileId)
        stats.coverEtag = m_db.scalar(u"SELECT etag FROM media WHERE fileId = ?"_s, {*stats.coverFileId})
                              .value_or(QVariant())
                              .toString();
    return stats;
}

QStringList DiscoverStore::subfoldersFromIndex(const QString &folder)
{
    const QString prefix = folder.endsWith(u'/') ? folder : folder + u'/';
    QString escaped = prefix;
    escaped.replace(u"\\"_s, u"\\\\"_s).replace(u"%"_s, u"\\%"_s).replace(u"_"_s, u"\\_"_s);
    auto statement = m_db.prepare(
        u"SELECT DISTINCT substr(rest, 1, instr(rest, '/') - 1) FROM (SELECT substr(path, ?) AS rest FROM media "
        u"WHERE path LIKE ? ESCAPE '\\' AND isLivePhotoVideo = 0 AND isArchived = 0) WHERE instr(rest, '/') > 1"_s);
    // SQLite counts characters (code points), not UTF-16 units.
    statement.bindAll({qint64(prefix.toUcs4().size() + 1), escaped + u'%'});
    QStringList result;
    while (statement.step()) {
        const QString name = statement.text(0);
        if (!name.startsWith(u'.'))
            result.append(name);
    }
    std::sort(result.begin(), result.end(), [](const QString &a, const QString &b) { return QString::localeAwareCompare(a, b) < 0; });
    return result;
}

} // namespace ncp::store
