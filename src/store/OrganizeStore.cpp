// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "OrganizeStore.h"

#include "SearchStore.h"
#include "domain/Cleanup.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>

using namespace Qt::StringLiterals;
using ncp::domain::SmartCondition;
using ncp::domain::SmartRule;

namespace ncp::store::Organize {

namespace {

double nowSeconds()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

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

/// `%`, `_` and `\` taken literally in a LIKE … ESCAPE '\'.
QString likeEscaped(const QString &text)
{
    QString escaped = text;
    escaped.replace(u"\\"_s, u"\\\\"_s).replace(u"%"_s, u"\\%"_s).replace(u"_"_s, u"\\_"_s);
    return escaped;
}

QString mediaTypeCondition(const QString &type, QList<SqlValue> &args)
{
    if (type == u"photo")
        return u"m.kind = 'image'"_s;
    if (type == u"video")
        return u"m.kind = 'video'"_s;
    if (type == u"livePhoto")
        return u"(m.kind = 'image' AND m.livePhotoPeer IS NOT NULL)"_s;
    if (type == u"screenshot") {
        QStringList parts;
        for (const auto &pattern : domain::Cleanup::screenshotLikePatterns()) {
            parts << u"lower(m.name) LIKE ?"_s;
            args << pattern;
        }
        return u"(m.kind = 'image' AND ("_s + parts.join(u" OR "_s) + u"))"_s;
    }
    if (type == u"raw") {
        QStringList parts{u"m.mimeType IN ('image/x-dcraw', 'image/x-adobe-dng')"_s};
        for (const auto &extension : {u"dng"_s, u"cr2"_s, u"cr3"_s, u"nef"_s, u"arw"_s, u"raf"_s, u"orf"_s, u"rw2"_s}) {
            parts << u"lower(m.name) LIKE ?"_s;
            args << u"%."_s + extension;
        }
        return u'(' + parts.join(u" OR "_s) + u')';
    }
    return u"0"_s;
}

QString conditionSql(const SmartCondition &c, QList<SqlValue> &args, double now)
{
    using T = SmartCondition::Type;
    QString sql;
    const QString value = c.value.trimmed();
    switch (c.type) {
    case T::Person:
        sql = u"m.fileId IN (SELECT fileId FROM personItem WHERE person = ? COLLATE NOCASE)"_s;
        args << value;
        break;
    case T::Place:
        sql = u"(m.place = ? COLLATE NOCASE OR m.placeCountry = ? COLLATE NOCASE OR m.fileId IN "
              u"(SELECT fileId FROM placeItem WHERE place = ? COLLATE NOCASE))"_s;
        args << value << value << value;
        break;
    case T::Tag:
        sql = u"m.fileId IN (SELECT ti.fileId FROM tagItem ti JOIN tag t ON t.id = ti.tagId WHERE t.name = ? COLLATE NOCASE)"_s;
        args << value;
        break;
    case T::Album:
        sql = u"m.fileId IN (SELECT ai.fileId FROM albumItem ai JOIN album a ON a.id = ai.albumId "
              u"WHERE a.title = ? COLLATE NOCASE OR a.name = ? COLLATE NOCASE)"_s;
        args << value << value;
        break;
    case T::Favorite: sql = u"m.isFavorite = 1"_s; break;
    case T::MediaType: sql = mediaTypeCondition(value, args); break;
    case T::DateRange:
        sql = u"(coalesce(m.capturedAt, m.modifiedAt) >= ? AND coalesce(m.capturedAt, m.modifiedAt) < ?)"_s;
        args << c.start << c.end;
        break;
    case T::WithinLastDays:
        sql = u"coalesce(m.capturedAt, m.modifiedAt) >= ?"_s;
        args << now - c.days * 86400.0;
        break;
    case T::OlderThanDays:
        sql = u"coalesce(m.capturedAt, m.modifiedAt) < ?"_s;
        args << now - c.days * 86400.0;
        break;
    case T::Folder: {
        // The folder and below; `/Photos/Cam` does not contain `/Photos/Camera`.
        QString folder = value;
        while (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        if (!folder.startsWith(u'/'))
            folder.prepend(u'/');
        sql = folder == u"/" ? u"1"_s : u"m.path LIKE ? ESCAPE '\\'"_s;
        if (folder != u"/")
            args << likeEscaped(folder) + u"/%"_s;
        break;
    }
    case T::Name:
        sql = u"m.name LIKE ? ESCAPE '\\'"_s;
        args << u'%' + likeEscaped(value) + u'%';
        break;
    case T::Text: {
        // What the search's free text looks at: name, place, country, caption, folder.
        const QString pattern = u'%' + likeEscaped(value) + u'%';
        sql = u"(m.name LIKE ? ESCAPE '\\' OR m.place LIKE ? ESCAPE '\\' OR m.placeCountry LIKE ? ESCAPE '\\' "
              u"OR m.caption LIKE ? ESCAPE '\\' OR m.path LIKE ? ESCAPE '\\')"_s;
        args << pattern << pattern << pattern << pattern << pattern;
        break;
    }
    case T::Camera: {
        // create-finish: the EXIF Insights reads from the server (`insightsExif`): make, model or the camera's name
        // contains the text, as the Apple app matches it.
        const QString pattern = u'%' + likeEscaped(value) + u'%';
        sql = u"m.fileId IN (SELECT fileId FROM insightsExif WHERE camera LIKE ? ESCAPE '\\' OR make LIKE ? ESCAPE '\\' "
              u"OR model LIKE ? ESCAPE '\\')"_s;
        args << pattern << pattern << pattern;
        break;
    }
    case T::Lens: {
        sql = u"m.fileId IN (SELECT fileId FROM insightsExif WHERE lens LIKE ? ESCAPE '\\')"_s;
        args << u'%' + likeEscaped(value) + u'%';
        break;
    }
    case T::Group: {
        QStringList parts;
        for (const auto &child : c.children) {
            if (!child.isIncomplete())
                parts << conditionSql(child, args, now);
        }
        sql = parts.isEmpty() ? (c.groupAll ? u"1"_s : u"0"_s) : u'(' + parts.join(c.groupAll ? u" AND "_s : u" OR "_s) + u')';
        break;
    }
    case T::Unsupported: sql = u"0"_s; break;
    }
    // NULL columns (no place, no caption) make a comparison unknown: "is not" counts them as not matching.
    return c.negated ? u"NOT coalesce(("_s + sql + u"), 0)"_s : sql;
}

QString orderBy(const SmartRule &rule)
{
    return rule.newestFirst ? u" ORDER BY coalesce(m.capturedAt, m.modifiedAt) DESC, m.fileId DESC"_s
                            : u" ORDER BY coalesce(m.capturedAt, m.modifiedAt) ASC, m.fileId ASC"_s;
}

} // namespace

void createTables(Database &db)
{
    db.exec(u"ALTER TABLE smartAlbum ADD COLUMN rules TEXT"_s);
    db.exec(QString::fromUtf16(uR"SQL(
CREATE TABLE IF NOT EXISTS folderRule (
    id TEXT PRIMARY KEY,
    json TEXT NOT NULL,
    position INTEGER NOT NULL DEFAULT 0,
    updatedAt REAL NOT NULL
);
CREATE TABLE IF NOT EXISTS folderRuleHandled (
    ruleId TEXT NOT NULL,
    fileId INTEGER NOT NULL,
    handledAt REAL NOT NULL,
    PRIMARY KEY (ruleId, fileId)
);
CREATE TABLE IF NOT EXISTS folderRuleLog (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    ruleId TEXT,
    ruleName TEXT,
    ranAt REAL NOT NULL,
    count INTEGER NOT NULL DEFAULT 0,
    device TEXT,
    error TEXT
);
CREATE TABLE IF NOT EXISTS libraryImport (
    key TEXT PRIMARY KEY,
    sources TEXT NOT NULL,
    destination TEXT,
    createdAt REAL NOT NULL,
    finishedAt REAL,
    summary TEXT
);
CREATE TABLE IF NOT EXISTS libraryImportItem (
    importKey TEXT NOT NULL,
    itemId TEXT NOT NULL,
    state TEXT NOT NULL,
    serverPath TEXT,
    fileId INTEGER,
    detail TEXT,
    updatedAt REAL NOT NULL,
    PRIMARY KEY (importKey, itemId)
);
)SQL"));
}

// MARK: - Smart album rules

QString ruleCondition(const SmartRule &rule, QList<SqlValue> &args, double now)
{
    QStringList parts;
    for (const auto &condition : rule.effectiveConditions())
        parts << conditionSql(condition, args, now);
    QString sql;
    switch (rule.match) {
    case SmartRule::Match::All: sql = parts.isEmpty() ? u"1"_s : parts.join(u" AND "_s); break;
    case SmartRule::Match::Any: sql = parts.isEmpty() ? u"0"_s : parts.join(u" OR "_s); break;
    case SmartRule::Match::None: sql = parts.isEmpty() ? u"1"_s : u"NOT coalesce(("_s + parts.join(u" OR "_s) + u"), 0)"_s; break;
    }
    return u"m.isLivePhotoVideo = 0 AND m.isArchived = 0 AND ("_s + sql + u')';
}

QSet<QString> ruleTables()
{
    return {u"media"_s, u"albumItem"_s, u"album"_s, u"placeItem"_s, u"personItem"_s, u"tagItem"_s, u"tag"_s, u"insightsExif"_s};
}

std::vector<GridItem> ruleItems(Database &db, const SmartRule &rule)
{
    std::vector<GridItem> result;
    if (rule.isEmpty())
        return result;
    QList<SqlValue> args;
    QString sql = u"SELECT "_s + gridColumns + u" FROM media m WHERE "_s + ruleCondition(rule, args, nowSeconds()) + orderBy(rule);
    if (rule.limit > 0)
        sql += u" LIMIT "_s + QString::number(rule.limit);
    auto statement = db.prepare(sql);
    statement.bindAll(args);
    while (statement.step())
        result.push_back(readGrid(statement));
    return result;
}

int ruleCount(Database &db, const SmartRule &rule, QList<FileId> *first, int firstCount)
{
    if (rule.isEmpty())
        return 0;
    QList<SqlValue> args;
    const QString condition = ruleCondition(rule, args, nowSeconds());
    auto count = db.prepare(u"SELECT count(*) FROM media m WHERE "_s + condition);
    count.bindAll(args);
    const int total = count.step() ? count.integer(0) : 0;
    if (first && firstCount > 0) {
        auto statement = db.prepare(u"SELECT m.fileId FROM media m WHERE "_s + condition + orderBy(rule) + u" LIMIT "_s +
                                    QString::number(firstCount));
        statement.bindAll(args);
        while (statement.step())
            first->append(statement.int64(0));
    }
    return rule.limit > 0 ? std::min(total, rule.limit) : total;
}

bool hasCameraDetails(Database &db)
{
    // create-finish: Insights' EXIF facts.
    return db.scalar(u"SELECT EXISTS (SELECT 1 FROM insightsExif WHERE camera IS NOT NULL OR lens IS NOT NULL LIMIT 1)"_s)
        .value_or(0)
        .toBool();
}

QStringList cameraNames(Database &db, bool lenses)
{
    QStringList result;
    auto s = db.prepare(lenses ? u"SELECT lens FROM insightsExif WHERE lens IS NOT NULL GROUP BY lens ORDER BY count(*) DESC LIMIT 200"_s
                               : u"SELECT camera FROM insightsExif WHERE camera IS NOT NULL GROUP BY camera ORDER BY count(*) DESC LIMIT 200"_s);
    while (s.step())
        result.append(s.text(0));
    return result;
}

std::optional<std::pair<QString, SmartRule>> smartAlbumRule(Database &db, const QString &id)
{
    auto s = db.prepare(u"SELECT name, filters, rules FROM smartAlbum WHERE id = ?"_s);
    s.bind(1, id);
    if (!s.step())
        return std::nullopt;
    const QString name = s.text(0);
    if (!s.isNull(2) && SmartRule::isRuleJson(s.text(2)))
        return std::pair{name, SmartRule::fromJsonString(s.text(2))};
    const auto filters = domain::SearchFilter::listFromJson(QJsonDocument::fromJson(s.text(1).toUtf8()).array());
    return std::pair{name, SmartRule::fromSearchFilters(filters)};
}

QString addRuleSmartAlbum(Database &db, const QString &name, const SmartRule &rule)
{
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    db.run(u"INSERT INTO smartAlbum(id, name, filters, createdAt, rules) VALUES (?, ?, '[]', ?, ?)"_s,
           {id, name, nowSeconds(), rule.toJsonString()});
    return id;
}

void updateSmartAlbumRule(Database &db, const QString &id, const QString &name, const SmartRule &rule)
{
    // The saved search chips stay as they were (older versions of the app still show those).
    db.run(u"UPDATE smartAlbum SET name = ?, rules = ? WHERE id = ?"_s, {name, rule.toJsonString(), id});
}

// MARK: - Folder rules

std::vector<domain::FolderRule> folderRules(Database &db)
{
    std::vector<domain::FolderRule> result;
    auto s = db.prepare(u"SELECT json FROM folderRule ORDER BY position, updatedAt"_s);
    while (s.step())
        result.push_back(domain::FolderRule::fromJson(QJsonDocument::fromJson(s.text(0).toUtf8()).object()));
    return result;
}

void saveFolderRule(Database &db, const domain::FolderRule &rule)
{
    const QString json = QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact));
    db.run(u"INSERT INTO folderRule(id, json, position, updatedAt) VALUES (?, ?, "
           u"(SELECT coalesce(max(position), 0) + 1 FROM folderRule), ?) "
           u"ON CONFLICT(id) DO UPDATE SET json = excluded.json, updatedAt = excluded.updatedAt"_s,
           {rule.id, json, nowSeconds()});
}

void removeFolderRule(Database &db, const QString &id)
{
    db.transaction([&] {
        db.run(u"DELETE FROM folderRule WHERE id = ?"_s, {id});
        db.run(u"DELETE FROM folderRuleHandled WHERE ruleId = ?"_s, {id});
    });
}

QHash<QString, QSet<FileId>> handledFiles(Database &db)
{
    QHash<QString, QSet<FileId>> result;
    auto s = db.prepare(u"SELECT ruleId, fileId FROM folderRuleHandled"_s);
    while (s.step())
        result[s.text(0)].insert(s.int64(1));
    return result;
}

void markHandled(Database &db, const QString &ruleId, const QList<FileId> &fileIds)
{
    if (fileIds.isEmpty())
        return;
    db.transaction([&] {
        auto s = db.prepare(u"INSERT OR IGNORE INTO folderRuleHandled(ruleId, fileId, handledAt) VALUES (?, ?, ?)"_s);
        const double now = nowSeconds();
        for (const auto id : fileIds) {
            s.bindAll({ruleId, id, now});
            s.run();
            s.reset();
        }
    });
}

void addLog(Database &db, const FolderRuleLogEntry &entry)
{
    db.transaction([&] {
        db.run(u"INSERT INTO folderRuleLog(ruleId, ruleName, ranAt, count, device, error) VALUES (?, ?, ?, ?, ?, ?)"_s,
               {sqlNullable(entry.ruleId), sqlNullable(entry.ruleName), entry.ranAt, qint64(entry.count), sqlNullable(entry.device),
                sqlNullable(entry.error)});
        db.run(u"DELETE FROM folderRuleLog WHERE id NOT IN (SELECT id FROM folderRuleLog ORDER BY ranAt DESC, id DESC LIMIT ?)"_s,
               {qint64(maxLogEntries)});
    });
}

std::vector<FolderRuleLogEntry> log(Database &db, int limit)
{
    std::vector<FolderRuleLogEntry> result;
    auto s = db.prepare(u"SELECT id, ruleId, ruleName, ranAt, count, device, error FROM folderRuleLog "
                        u"ORDER BY ranAt DESC, id DESC LIMIT ?"_s);
    s.bind(1, qint64(limit));
    while (s.step())
        result.push_back({s.int64(0), s.text(1), s.text(2), s.real(3), s.integer(4), s.text(5), s.text(6)});
    return result;
}

QList<domain::FolderRulePlanner::Photo> folderRulePhotos(Database &db, const QStringList &folders)
{
    QList<domain::FolderRulePlanner::Photo> result;
    QStringList conditions;
    QList<SqlValue> args;
    for (QString folder : folders) {
        while (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        if (folder == u"/") {
            conditions = {u"1"_s};
            args.clear();
            break;
        }
        conditions << u"path LIKE ? ESCAPE '\\'"_s;
        args << likeEscaped(folder) + u"/%"_s;
    }
    if (conditions.isEmpty())
        return result;
    auto s = db.prepare(u"SELECT fileId, path, etag, coalesce(capturedAt, modifiedAt), captureOffset, coalesce(uploadedAt, modifiedAt), "
                        u"isArchived, isLivePhotoVideo, mountType, livePhotoPeer FROM media WHERE ("_s +
                        conditions.join(u" OR "_s) + u") ORDER BY coalesce(uploadedAt, modifiedAt), fileId"_s);
    s.bindAll(args);
    while (s.step()) {
        domain::FolderRulePlanner::Photo photo;
        photo.fileId = s.int64(0);
        photo.path = s.text(1);
        photo.etag = s.text(2);
        photo.time = s.real(3);
        photo.offset = s.optInt(4);
        photo.arrivedAt = s.real(5);
        photo.isArchived = s.boolean(6);
        photo.isLivePhotoVideo = s.boolean(7);
        photo.isOwn = s.text(8).isEmpty();
        if (!s.isNull(9))
            photo.livePhotoPeer = s.int64(9);
        result.append(photo);
    }
    return result;
}

QHash<QString, QSet<FileId>> albumMembers(Database &db)
{
    QHash<QString, QSet<FileId>> result;
    auto s = db.prepare(u"SELECT lower(a.title), ai.fileId FROM albumItem ai JOIN album a ON a.id = ai.albumId WHERE a.kind = 'own'"_s);
    while (s.step())
        result[s.text(0)].insert(s.int64(1));
    return result;
}

// MARK: - Library import journal

static ImportRun readRun(const Statement &s)
{
    ImportRun run;
    run.key = s.text(0);
    const auto array = QJsonDocument::fromJson(s.text(1).toUtf8()).array();
    for (const auto &value : array)
        run.sources.append(value.toString());
    run.destination = s.text(2);
    run.createdAt = s.real(3);
    run.finishedAt = s.isNull(4) ? 0 : s.real(4);
    run.summary = s.text(5);
    return run;
}

void saveImportRun(Database &db, const ImportRun &run)
{
    const QString sources = QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(run.sources)).toJson(QJsonDocument::Compact));
    db.run(u"INSERT INTO libraryImport(key, sources, destination, createdAt) VALUES (?, ?, ?, ?) "
           u"ON CONFLICT(key) DO UPDATE SET sources = excluded.sources, destination = excluded.destination, finishedAt = NULL"_s,
           {run.key, sources, run.destination, run.createdAt > 0 ? run.createdAt : nowSeconds()});
}

std::optional<ImportRun> importRun(Database &db, const QString &key)
{
    auto s = db.prepare(u"SELECT key, sources, destination, createdAt, finishedAt, summary FROM libraryImport WHERE key = ?"_s);
    s.bind(1, key);
    if (!s.step())
        return std::nullopt;
    return readRun(s);
}

std::optional<ImportRun> unfinishedImportRun(Database &db)
{
    auto s = db.prepare(u"SELECT key, sources, destination, createdAt, finishedAt, summary FROM libraryImport "
                        u"WHERE finishedAt IS NULL ORDER BY createdAt DESC LIMIT 1"_s);
    if (!s.step())
        return std::nullopt;
    return readRun(s);
}

void finishImportRun(Database &db, const QString &key, const QString &summary)
{
    db.run(u"UPDATE libraryImport SET finishedAt = ?, summary = ? WHERE key = ?"_s, {nowSeconds(), summary, key});
}

void removeImportRun(Database &db, const QString &key)
{
    db.transaction([&] {
        db.run(u"DELETE FROM libraryImport WHERE key = ?"_s, {key});
        db.run(u"DELETE FROM libraryImportItem WHERE importKey = ?"_s, {key});
    });
}

QHash<QString, ImportItemState> importItems(Database &db, const QString &key)
{
    QHash<QString, ImportItemState> result;
    auto s = db.prepare(u"SELECT itemId, state, serverPath, fileId, detail FROM libraryImportItem WHERE importKey = ?"_s);
    s.bind(1, key);
    while (s.step())
        result.insert(s.text(0), {s.text(1), s.text(2), s.isNull(3) ? 0 : s.int64(3), s.text(4)});
    return result;
}

void setImportItem(Database &db, const QString &key, const QString &itemId, const ImportItemState &state)
{
    db.run(u"INSERT OR REPLACE INTO libraryImportItem(importKey, itemId, state, serverPath, fileId, detail, updatedAt) "
           u"VALUES (?, ?, ?, ?, ?, ?, ?)"_s,
           {key, itemId, state.state, sqlNullable(state.serverPath), state.fileId ? SqlValue(state.fileId) : SqlValue(nullptr),
            sqlNullable(state.detail), nowSeconds()});
}

} // namespace ncp::store::Organize
