// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosStore/Queries/CullingStore.swift, InsightsStore.swift.

#include "CullStore.h"

#include <QDateTime>

#include <bit>

using namespace Qt::StringLiterals;

namespace ncp::store {

namespace {

double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

QString flagName(domain::CullFlag flag)
{
    switch (flag) {
    case domain::CullFlag::Pick:
        return u"pick"_s;
    case domain::CullFlag::Reject:
        return u"reject"_s;
    case domain::CullFlag::None:
        break;
    }
    return u"none"_s;
}

domain::CullFlag flagFromName(const QString &name)
{
    if (name == u"pick")
        return domain::CullFlag::Pick;
    if (name == u"reject")
        return domain::CullFlag::Reject;
    return domain::CullFlag::None;
}

/// The photos of the library the photographer features look at: images of the timeline, no Live Photo motion parts,
/// nothing archived.
const QString libraryPhotos = u"m.kind = 'image' AND m.isLivePhotoVideo = 0 AND m.isArchived = 0"_s;

} // namespace

void CullStore::createSchema(Database &db)
{
    db.exec(QString::fromUtf16(uR"SQL(
CREATE TABLE IF NOT EXISTS cullPendingMark (
    sourceId TEXT NOT NULL,
    relativePath TEXT NOT NULL,
    rating INTEGER NOT NULL DEFAULT 0,
    flag TEXT NOT NULL DEFAULT 'none',
    createdAt REAL NOT NULL,
    PRIMARY KEY (sourceId, relativePath)
);
CREATE TABLE IF NOT EXISTS similarPrint (
    fileId INTEGER PRIMARY KEY,
    etag TEXT NOT NULL,
    dhash INTEGER,
    phash INTEGER,
    histogram BLOB,
    sharpness REAL,
    analysedAt REAL NOT NULL
);
CREATE TABLE IF NOT EXISTS insightsExif (
    fileId INTEGER PRIMARY KEY,
    etag TEXT NOT NULL,
    camera TEXT,
    lens TEXT,
    focalLength REAL,
    focalLength35 REAL,
    aperture REAL,
    iso INTEGER,
    exposure REAL,
    hour INTEGER
);
)SQL"));
}

// MARK: - Ratings and flags

std::pair<QString, QList<SqlValue>> CullStore::nameCondition(const QStringList &names, const QString &column)
{
    QList<SqlValue> args;
    for (const auto &name : names)
        args << name;
    return {column + u" COLLATE NOCASE IN ("_s + placeholders(names.size()) + u')', args};
}

std::pair<QString, QList<SqlValue>> CullStore::condition(const domain::CullFilter &filter, const QString &column)
{
    using K = domain::CullFilter::Kind;
    auto filesWith = [](const QStringList &names) {
        auto [condition, args] = nameCondition(names);
        return std::pair{u"SELECT tagItem.fileId FROM tagItem JOIN tag ON tag.id = tagItem.tagId WHERE "_s + condition, args};
    };
    auto inside = [&](const QStringList &names) {
        auto [sql, args] = filesWith(names);
        return std::pair{column + u" IN ("_s + sql + u')', args};
    };
    auto outside = [&](const QStringList &names) {
        auto [sql, args] = filesWith(names);
        return std::pair{column + u" NOT IN ("_s + sql + u')', args};
    };
    switch (filter.kind) {
    case K::All:
        return {};
    case K::Picks:
        return inside({domain::CullTags::pick});
    case K::Rejected: {
        auto rejected = inside({domain::CullTags::rejected});
        auto notPicked = outside({domain::CullTags::pick});
        return {rejected.first + u" AND "_s + notPicked.first, rejected.second + notPicked.second};
    }
    case K::Unflagged:
        return outside({domain::CullTags::pick, domain::CullTags::rejected});
    case K::NotRejected: {
        auto notRejected = outside({domain::CullTags::rejected});
        auto picked = inside({domain::CullTags::pick});
        return {u'(' + notRejected.first + u" OR "_s + picked.first + u')', notRejected.second + picked.second};
    }
    case K::Rating:
        return inside(domain::CullTags::ratingNames().mid(std::clamp(filter.stars, 1, domain::CullTags::maxRating) - 1));
    case K::Unrated:
        return outside(domain::CullTags::ratingNames());
    }
    return {};
}

QHash<FileId, domain::CullMark> CullStore::marks()
{
    auto [condition, args] = nameCondition(domain::CullTags::allNames());
    auto s = m_db.prepare(u"SELECT tagItem.fileId, tag.name FROM tagItem JOIN tag ON tag.id = tagItem.tagId WHERE "_s + condition);
    s.bindAll(args);
    QHash<FileId, QStringList> names;
    while (s.step())
        names[s.int64(0)].append(s.text(1));
    QHash<FileId, domain::CullMark> result;
    for (auto it = names.cbegin(); it != names.cend(); ++it) {
        const auto mark = domain::CullTags::mark(it.value());
        if (!mark.isEmpty())
            result.insert(it.key(), mark);
    }
    return result;
}

QHash<FileId, QList<std::pair<qint64, QString>>> CullStore::cullingTags(const QList<FileId> &fileIds)
{
    QHash<FileId, QList<std::pair<qint64, QString>>> result;
    auto [condition, args] = nameCondition(domain::CullTags::allNames());
    for (qsizetype start = 0; start < fileIds.size(); start += 500) {
        const auto chunk = fileIds.mid(start, 500);
        auto s = m_db.prepare(u"SELECT tagItem.fileId, tag.id, tag.name FROM tagItem JOIN tag ON tag.id = tagItem.tagId "
                              u"WHERE tagItem.fileId IN ("_s + idList(chunk) + u") AND "_s + condition);
        s.bindAll(args);
        while (s.step())
            result[s.int64(0)].append({s.int64(1), s.text(2)});
    }
    return result;
}

QHash<QString, CullTag> CullStore::knownTags()
{
    auto [condition, args] = nameCondition(domain::CullTags::allNames(), u"name"_s);
    auto s = m_db.prepare(u"SELECT id, name, isUserVisible, isUserAssignable, canAssign FROM tag WHERE "_s + condition + u" ORDER BY id"_s);
    s.bindAll(args);
    QHash<QString, CullTag> result;
    while (s.step()) {
        const auto meaning = domain::CullTags::meaning(s.text(1));
        if (!meaning)
            continue;
        const QString key = domain::CullTags::name(*meaning).value_or(QString());
        if (key.isEmpty() || result.contains(key))
            continue;
        result.insert(key, {s.int64(0), s.text(1), s.boolean(2), s.boolean(3), s.boolean(4)});
    }
    return result;
}

QList<FileId> CullStore::items(const domain::CullFilter &filter)
{
    QString sql = u"SELECT m.fileId FROM media m WHERE m.isLivePhotoVideo = 0 AND m.isArchived = 0"_s;
    auto [condition, args] = CullStore::condition(filter);
    if (!condition.isEmpty())
        sql += u" AND "_s + condition;
    sql += u" ORDER BY coalesce(m.capturedAt, m.modifiedAt) DESC, m.fileId DESC"_s;
    auto s = m_db.prepare(sql);
    s.bindAll(args);
    QList<FileId> result;
    while (s.step())
        result.append(s.int64(0));
    return result;
}

// MARK: - Marks from the import window

void CullStore::setPendingMark(const QString &sourceId, const QString &relativePath, const domain::CullMark &mark)
{
    if (mark.isEmpty()) {
        removePendingMark(sourceId, relativePath);
        return;
    }
    m_db.run(u"INSERT OR REPLACE INTO cullPendingMark (sourceId, relativePath, rating, flag, createdAt) VALUES (?, ?, ?, ?, ?)"_s,
             {sourceId, relativePath, qint64(mark.rating), flagName(mark.flag), now()});
}

std::vector<CullStore::PendingMark> CullStore::pendingMarks()
{
    std::vector<PendingMark> result;
    auto s = m_db.prepare(u"SELECT sourceId, relativePath, rating, flag FROM cullPendingMark"_s);
    while (s.step())
        result.push_back({s.text(0), s.text(1), domain::CullMark(s.integer(2), flagFromName(s.text(3)))});
    return result;
}

std::optional<FileId> CullStore::uploadedFile(const QString &sourceId, const QString &relativePath)
{
    auto s = m_db.prepare(u"SELECT serverFileId, serverPath FROM backupFile WHERE sourceId = ? AND relativePath = ? "
                          u"AND state IN ('uploaded', 'matched')"_s);
    s.bindAll({sourceId, relativePath});
    if (!s.step())
        return std::nullopt;
    if (!s.isNull(0) && s.int64(0) > 0)
        return s.int64(0);
    const QString path = s.text(1);
    if (path.isEmpty())
        return std::nullopt;
    const auto id = m_db.scalar(u"SELECT fileId FROM media WHERE path = ?"_s, {path});
    if (!id || id->isNull())
        return std::nullopt;
    return id->toLongLong();
}

void CullStore::removePendingMark(const QString &sourceId, const QString &relativePath)
{
    m_db.run(u"DELETE FROM cullPendingMark WHERE sourceId = ? AND relativePath = ?"_s, {sourceId, relativePath});
}

void CullStore::prunePendingMarks(double olderThan)
{
    m_db.run(u"DELETE FROM cullPendingMark WHERE createdAt < ?"_s, {now() - olderThan * 86400});
}

// MARK: - Similar photos

std::vector<CullStore::Pending> CullStore::photosWithoutPrint(int limit)
{
    std::vector<Pending> result;
    auto s = m_db.prepare(u"SELECT m.fileId, m.etag, m.mimeType, m.hasPreview FROM media m "
                          u"LEFT JOIN similarPrint p ON p.fileId = m.fileId WHERE "_s + libraryPhotos +
                          u" AND (p.fileId IS NULL OR p.etag != m.etag) "
                          u"ORDER BY coalesce(m.capturedAt, m.modifiedAt) DESC, m.fileId DESC LIMIT ?"_s);
    s.bind(1, qint64(limit));
    while (s.step())
        result.push_back({s.int64(0), s.text(1), s.text(2), s.boolean(3)});
    return result;
}

void CullStore::savePrint(FileId fileId, const QString &etag, const std::optional<domain::SimilarPrint> &print)
{
    if (!print) {
        m_db.run(u"INSERT OR REPLACE INTO similarPrint (fileId, etag, analysedAt) VALUES (?, ?, ?)"_s, {fileId, etag, now()});
        return;
    }
    m_db.run(u"INSERT OR REPLACE INTO similarPrint (fileId, etag, dhash, phash, histogram, sharpness, analysedAt) "
             u"VALUES (?, ?, ?, ?, ?, ?, ?)"_s,
             {fileId, etag, std::bit_cast<qint64>(print->dhash), std::bit_cast<qint64>(print->phash), print->histogramBytes(),
              print->sharpness, now()});
}

static domain::SimilarPrint readPrint(const Statement &s, int column)
{
    domain::SimilarPrint print;
    print.dhash = std::bit_cast<quint64>(s.int64(column));
    print.phash = std::bit_cast<quint64>(s.int64(column + 1));
    print.histogram = domain::SimilarPrint::histogramFromBytes(s.blob(column + 2));
    print.sharpness = s.real(column + 3);
    return print;
}

std::optional<domain::SimilarPrint> CullStore::print(FileId fileId)
{
    auto s = m_db.prepare(u"SELECT p.dhash, p.phash, p.histogram, p.sharpness FROM similarPrint p JOIN media m ON m.fileId = p.fileId "
                          u"WHERE p.fileId = ? AND p.etag = m.etag AND p.dhash IS NOT NULL"_s);
    s.bind(1, fileId);
    if (!s.step())
        return std::nullopt;
    return readPrint(s, 0);
}

std::vector<CullStore::PrintRow> CullStore::prints()
{
    std::vector<PrintRow> result;
    auto s = m_db.prepare(u"SELECT m.fileId, coalesce(m.capturedAt, m.modifiedAt), p.dhash, p.phash, p.histogram, p.sharpness, "
                          u"m.isFavorite, m.size, m.name, m.path, m.permissions FROM media m JOIN similarPrint p ON p.fileId = m.fileId "
                          u"WHERE "_s + libraryPhotos + u" AND p.etag = m.etag AND p.dhash IS NOT NULL "
                          u"ORDER BY coalesce(m.capturedAt, m.modifiedAt), m.fileId"_s);
    while (s.step()) {
        PrintRow row;
        row.id = s.int64(0);
        row.date = s.real(1);
        row.print = readPrint(s, 2);
        row.isFavorite = s.boolean(6);
        row.size = s.int64(7);
        row.name = s.text(8);
        row.path = s.text(9);
        row.canDelete = Permissions{s.text(10)}.canDelete() || s.text(10).isEmpty();
        result.push_back(std::move(row));
    }
    return result;
}

std::pair<int, int> CullStore::printProgress()
{
    const int all = m_db.scalar(u"SELECT count(*) FROM media m WHERE "_s + libraryPhotos).value_or(0).toInt();
    const int done = m_db.scalar(u"SELECT count(*) FROM media m JOIN similarPrint p ON p.fileId = m.fileId AND p.etag = m.etag WHERE "_s
                                 + libraryPhotos)
                         .value_or(0)
                         .toInt();
    return {done, all};
}

void CullStore::prunePrints()
{
    m_db.run(u"DELETE FROM similarPrint WHERE fileId NOT IN (SELECT fileId FROM media)"_s);
}

void CullStore::deletePrints()
{
    m_db.run(u"DELETE FROM similarPrint"_s);
}

// MARK: - Insights

std::vector<CullStore::ExifPending> CullStore::photosWithoutExif(int limit)
{
    std::vector<ExifPending> result;
    auto s = m_db.prepare(u"SELECT m.fileId, m.etag FROM media m LEFT JOIN insightsExif e ON e.fileId = m.fileId WHERE "_s
                          + libraryPhotos + u" AND (e.fileId IS NULL OR e.etag != m.etag) "
                          u"ORDER BY coalesce(m.capturedAt, m.modifiedAt) DESC, m.fileId DESC LIMIT ?"_s);
    s.bind(1, qint64(limit));
    while (s.step())
        result.push_back({s.int64(0), s.text(1)});
    return result;
}

void CullStore::saveExif(FileId fileId, const QString &etag, const domain::ExifFacts &f)
{
    // create-finish: make and model (migration 10) for the smart albums' camera conditions.
    m_db.run(u"INSERT OR REPLACE INTO insightsExif (fileId, etag, camera, lens, focalLength, focalLength35, aperture, iso, "
             u"exposure, hour, make, model) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"_s,
             {fileId, etag, sqlValue(f.camera), sqlValue(f.lens), sqlValue(f.focalLength), sqlValue(f.focalLength35),
              sqlValue(f.aperture), sqlValue(f.iso), sqlValue(f.exposure), sqlValue(f.hour), sqlValue(f.make), sqlValue(f.model)});
}

static domain::ExifFacts readFacts(const Statement &s, int c)
{
    domain::ExifFacts f;
    if (!s.isNull(c))
        f.camera = s.text(c);
    if (!s.isNull(c + 1))
        f.lens = s.text(c + 1);
    f.focalLength = s.optReal(c + 2);
    f.focalLength35 = s.optReal(c + 3);
    f.aperture = s.optReal(c + 4);
    f.iso = s.optInt(c + 5);
    f.exposure = s.optReal(c + 6);
    f.hour = s.optInt(c + 7);
    return f;
}

std::optional<domain::ExifFacts> CullStore::exif(FileId fileId)
{
    auto s = m_db.prepare(u"SELECT e.camera, e.lens, e.focalLength, e.focalLength35, e.aperture, e.iso, e.exposure, e.hour "
                          u"FROM insightsExif e JOIN media m ON m.fileId = e.fileId WHERE e.fileId = ? AND e.etag = m.etag"_s);
    s.bind(1, fileId);
    if (!s.step())
        return std::nullopt;
    return readFacts(s, 0);
}

std::vector<std::pair<FileId, domain::InsightsRow>> CullStore::insightsRows()
{
    const auto allMarks = marks();
    std::vector<std::pair<FileId, domain::InsightsRow>> result;
    auto s = m_db.prepare(u"SELECT m.fileId, e.camera, e.lens, e.focalLength, e.focalLength35, e.aperture, e.iso, e.exposure, e.hour "
                          u"FROM media m JOIN insightsExif e ON e.fileId = m.fileId AND e.etag = m.etag WHERE "_s + libraryPhotos +
                          u" ORDER BY coalesce(m.capturedAt, m.modifiedAt) DESC, m.fileId DESC"_s);
    while (s.step()) {
        const FileId id = s.int64(0);
        result.push_back({id, {readFacts(s, 1), allMarks.value(id)}});
    }
    return result;
}

std::pair<int, int> CullStore::exifProgress()
{
    const int all = m_db.scalar(u"SELECT count(*) FROM media m WHERE "_s + libraryPhotos).value_or(0).toInt();
    const int done = m_db.scalar(u"SELECT count(*) FROM media m JOIN insightsExif e ON e.fileId = m.fileId AND e.etag = m.etag WHERE "_s
                                 + libraryPhotos)
                         .value_or(0)
                         .toInt();
    return {done, all};
}

void CullStore::pruneExif()
{
    m_db.run(u"DELETE FROM insightsExif WHERE fileId NOT IN (SELECT fileId FROM media)"_s);
}

} // namespace ncp::store
