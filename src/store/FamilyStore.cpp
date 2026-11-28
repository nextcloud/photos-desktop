// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosStore/Queries/FamilyStore.swift.

#include "FamilyStore.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::store {

namespace {

QString familyIdList(const QList<FileId> &ids)
{
    QStringList parts;
    parts.reserve(ids.size());
    for (const auto id : ids)
        parts.append(QString::number(id));
    return parts.join(u',');
}

/// The rows the library shows: no Live Photo motion parts, nothing archived.
const QString visible = u"media.isLivePhotoVideo = 0 AND media.isArchived = 0"_s;

} // namespace

QString FamilyStore::decisionName(Decision decision)
{
    switch (decision) {
    case Decision::Moved:
        return u"moved"_s;
    case Decision::Copied:
        return u"copied"_s;
    case Decision::Dismissed:
        return u"dismissed"_s;
    }
    return u"dismissed"_s;
}

void FamilyStore::createTables(Database &db)
{
    db.exec(u"CREATE TABLE IF NOT EXISTS familyDecision (fileId INTEGER PRIMARY KEY, decision TEXT NOT NULL, "
            u"decidedAt REAL NOT NULL)"_s);
}

QString FamilyStore::likePrefix(const QString &folder)
{
    QString escaped = folder;
    if (escaped.endsWith(u'/'))
        escaped.chop(1);
    escaped.replace(u"\\"_s, u"\\\\"_s).replace(u"%"_s, u"\\%"_s).replace(u"_"_s, u"\\_"_s);
    return escaped + u"/%"_s;
}

QSet<FileId> FamilyStore::decidedFileIds()
{
    QSet<FileId> result;
    auto statement = m_store.db().prepare(u"SELECT fileId FROM familyDecision"_s);
    while (statement.step())
        result.insert(statement.int64(0));
    return result;
}

void FamilyStore::record(Decision decision, const QList<FileId> &fileIds, const QDateTime &at)
{
    auto &db = m_store.db();
    db.transaction([&] {
        auto statement = db.prepare(u"INSERT OR REPLACE INTO familyDecision(fileId, decision, decidedAt) VALUES (?, ?, ?)"_s);
        for (const auto id : fileIds) {
            statement.reset();
            statement.bind(1, id).bind(2, decisionName(decision)).bind(3, double(at.toMSecsSinceEpoch()) / 1000.0);
            statement.run();
        }
    });
}

void FamilyStore::forgetDecisions()
{
    m_store.db().run(u"DELETE FROM familyDecision"_s);
}

void FamilyStore::forgetDismissed()
{
    m_store.db().run(u"DELETE FROM familyDecision WHERE decision = 'dismissed'"_s);
}

int FamilyStore::decisionCount(Decision decision)
{
    return m_store.db().scalar(u"SELECT count(*) FROM familyDecision WHERE decision = ?"_s, {decisionName(decision)}).value_or(0).toInt();
}

std::vector<domain::FamilyCandidate> FamilyStore::candidates(const QStringList &members, const QList<Day> &days,
                                                             const QString &familyFolder, const QStringList &excludedFolders)
{
    if (members.isEmpty() && days.isEmpty())
        return {};
    QStringList conditions{visible, u"media.mountType = ''"_s};
    QList<SqlValue> args;
    QStringList folders = excludedFolders;
    if (!familyFolder.isEmpty())
        folders.append(familyFolder);
    for (const auto &prefix : folders) {
        conditions.append(u"media.path NOT LIKE ? ESCAPE '\\'"_s);
        args.append(likePrefix(prefix));
    }
    QStringList matches;
    if (!members.isEmpty()) {
        QStringList marks;
        for (const auto &member : members) {
            marks.append(u"?"_s);
            args.append(member);
        }
        matches.append(u"media.fileId IN (SELECT fileId FROM personItem WHERE person IN ("_s + marks.join(u", "_s) + u"))"_s);
    }
    for (const auto &day : days) {
        matches.append(u"(media.timestamp >= ? AND media.timestamp < ?)"_s);
        args.append(double(day.start.toSecsSinceEpoch()));
        args.append(double(day.end.toSecsSinceEpoch()));
    }
    auto statement = m_store.db().prepare(u"SELECT media.fileId FROM media WHERE "_s + conditions.join(u" AND "_s) + u" AND ("_s +
                                          matches.join(u" OR "_s) + u')');
    statement.bindAll(args);
    QList<FileId> ids;
    while (statement.step())
        ids.append(statement.int64(0));
    const auto items = m_store.items(ids);
    QHash<FileId, QSet<QString>> people;
    for (qsizetype start = 0; start < ids.size(); start += 500) {
        auto rows = m_store.db().prepare(u"SELECT fileId, person FROM personItem WHERE person GLOB '*[^0-9]*' AND fileId IN ("_s +
                                         familyIdList(ids.mid(start, 500)) + u')');
        while (rows.step())
            people[rows.int64(0)].insert(rows.text(1));
    }
    std::vector<domain::FamilyCandidate> result;
    result.reserve(items.size());
    for (const auto &item : items)
        result.push_back({item, people.value(item.fileId)});
    return result;
}

std::vector<domain::FamilyFolderMoment> FamilyStore::folderMoments(const QString &folder, int limit)
{
    std::vector<domain::FamilyFolderMoment> result;
    if (folder.isEmpty())
        return result;
    auto statement = m_store.db().prepare(u"SELECT media.timestamp, media.latitude, media.longitude, media.place FROM media WHERE "_s +
                                          visible + u" AND media.path LIKE ? ESCAPE '\\' ORDER BY media.timestamp DESC LIMIT ?"_s);
    statement.bind(1, likePrefix(folder)).bind(2, qint64(limit));
    while (statement.step()) {
        domain::FamilyFolderMoment moment;
        moment.timestamp = statement.real(0);
        if (!statement.isNull(1) && !statement.isNull(2)) {
            const domain::GeoCoordinate coordinate{statement.real(1), statement.real(2)};
            if (coordinate.isValid())
                moment.coordinate = coordinate;
        }
        moment.place = statement.text(3);
        result.push_back(moment);
    }
    return result;
}

QList<std::pair<QString, int>> FamilyStore::namedPeople()
{
    QList<std::pair<QString, int>> result;
    auto statement = m_store.db().prepare(
        u"SELECT name, itemCount FROM person WHERE name GLOB '*[^0-9]*' AND itemCount != 0 ORDER BY itemCount DESC, name"_s);
    while (statement.step())
        result.append({statement.text(0), statement.integer(1)});
    return result;
}

std::vector<MediaItem> FamilyStore::photosTaken(const QDateTime &start, const QDateTime &end, const QStringList &excludedFolders)
{
    QStringList conditions{visible, u"media.mountType = ''"_s, u"media.timestamp >= ?"_s, u"media.timestamp < ?"_s};
    QList<SqlValue> args{double(start.toSecsSinceEpoch()), double(end.toSecsSinceEpoch())};
    for (const auto &prefix : excludedFolders) {
        conditions.append(u"media.path NOT LIKE ? ESCAPE '\\'"_s);
        args.append(likePrefix(prefix));
    }
    auto statement = m_store.db().prepare(u"SELECT media.fileId FROM media WHERE "_s + conditions.join(u" AND "_s) +
                                          u" ORDER BY media.timestamp DESC, media.fileId DESC LIMIT 2000"_s);
    statement.bindAll(args);
    QList<FileId> ids;
    while (statement.step())
        ids.append(statement.int64(0));
    auto items = m_store.items(ids);
    // `items()` reads in id order: back to newest first.
    QHash<FileId, int> order;
    for (int i = 0; i < ids.size(); ++i)
        order.insert(ids[i], i);
    std::sort(items.begin(), items.end(),
              [&](const MediaItem &a, const MediaItem &b) { return order.value(a.fileId) < order.value(b.fileId); });
    return items;
}

QHash<FileId, QString> FamilyStore::livePhotoVideos(const QList<FileId> &fileIds)
{
    QHash<FileId, QString> result;
    for (qsizetype start = 0; start < fileIds.size(); start += 500) {
        auto statement = m_store.db().prepare(u"SELECT photo.fileId, video.path FROM media AS photo JOIN media AS video ON "
                                              u"video.fileId = photo.livePhotoPeer WHERE video.isLivePhotoVideo = 1 AND "
                                              u"photo.fileId IN ("_s +
                                              familyIdList(fileIds.mid(start, 500)) + u')');
        while (statement.step())
            result.insert(statement.int64(0), statement.text(1));
    }
    return result;
}

} // namespace ncp::store
