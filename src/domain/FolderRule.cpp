// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderRule.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QTimeZone>

using namespace Qt::StringLiterals;

namespace ncp::domain {

bool FolderRule::isRunnable() const
{
    if (!enabled || folder.trimmed().isEmpty() || !folder.startsWith(u'/'))
        return false;
    switch (action) {
    case Action::AddToAlbum: return !album.trimmed().isEmpty();
    case Action::MoveToDateFolders: return pattern.contains(u'{');
    }
    return false;
}

QString FolderRule::actionName() const
{
    return action == Action::AddToAlbum ? u"addToAlbum"_s : u"moveToDateFolders"_s;
}

std::optional<FolderRule::Action> FolderRule::actionFromName(const QString &name)
{
    if (name == u"addToAlbum")
        return Action::AddToAlbum;
    if (name == u"moveToDateFolders")
        return Action::MoveToDateFolders;
    return std::nullopt;
}

QJsonObject FolderRule::toJson() const
{
    return {{u"id"_s, id},
            {u"name"_s, name},
            {u"enabled"_s, enabled},
            {u"folder"_s, folder},
            {u"includeSubfolders"_s, includeSubfolders},
            {u"action"_s, actionName()},
            {u"album"_s, album},
            {u"pattern"_s, pattern},
            {u"includesExisting"_s, includesExisting},
            {u"createdAt"_s, createdAt}};
}

FolderRule FolderRule::fromJson(const QJsonObject &json)
{
    FolderRule rule;
    rule.id = json.value(u"id").toString();
    rule.name = json.value(u"name").toString();
    rule.enabled = json.value(u"enabled").toBool(true);
    rule.folder = json.value(u"folder").toString();
    rule.includeSubfolders = json.value(u"includeSubfolders").toBool();
    const auto action = actionFromName(json.value(u"action").toString());
    if (action) {
        rule.action = *action;
    } else {
        // An action of a newer version: kept, never run here.
        rule.enabled = false;
    }
    rule.album = json.value(u"album").toString();
    rule.pattern = json.value(u"pattern").toString(u"{year}/{month}"_s);
    rule.includesExisting = json.value(u"includesExisting").toBool();
    rule.createdAt = json.value(u"createdAt").toDouble();
    return rule;
}

namespace FolderRulePlanner {

static QString withoutTrailingSlash(QString folder)
{
    while (folder.size() > 1 && folder.endsWith(u'/'))
        folder.chop(1);
    return folder;
}

bool isInFolder(const QString &path, const QString &folder, bool includeSubfolders)
{
    const QString base = withoutTrailingSlash(folder);
    const QString prefix = base == u"/" ? base : base + u'/';
    if (!path.startsWith(prefix, Qt::CaseSensitive) || path.size() <= prefix.size())
        return false;
    return includeSubfolders || !path.mid(prefix.size()).contains(u'/');
}

QString dateFolder(const QString &folder, const QString &pattern, double time, std::optional<int> offset)
{
    const QDateTime date = offset ? QDateTime::fromSecsSinceEpoch(qint64(time), QTimeZone::fromSecondsAheadOfUtc(*offset))
                                  : QDateTime::fromSecsSinceEpoch(qint64(time));
    auto two = [](int value) { return QString::number(value).rightJustified(2, u'0'); };
    QString sub = pattern;
    sub.replace(u"{year}"_s, QString::number(date.date().year()).rightJustified(4, u'0'));
    sub.replace(u"{month}"_s, two(date.date().month()));
    sub.replace(u"{day}"_s, two(date.date().day()));
    // No way out of the watched folder.
    QStringList parts;
    for (const auto &part : sub.split(u'/', Qt::SkipEmptyParts)) {
        const QString clean = part.trimmed();
        if (!clean.isEmpty() && clean != u"." && clean != u"..")
            parts.append(clean);
    }
    const QString base = withoutTrailingSlash(folder);
    return parts.isEmpty() ? base : (base == u"/" ? QString() : base) + u'/' + parts.join(u'/');
}

QList<Step> plan(const QList<FolderRule> &rules, const QList<Photo> &photos, const QHash<QString, QSet<FileId>> &handled,
                 const QHash<QString, QSet<FileId>> &albumMembers, int maxPerRule)
{
    QList<Step> steps;
    QHash<FileId, const Photo *> byId;
    for (const auto &photo : photos)
        byId.insert(photo.fileId, &photo);
    // A photo moved by one rule is not moved again by another in the same run.
    QSet<FileId> moved;
    for (const auto &rule : rules) {
        if (!rule.isRunnable())
            continue;
        const auto done = handled.value(rule.id);
        const auto members = albumMembers.value(rule.album.trimmed().toLower());
        const bool move = rule.action == FolderRule::Action::MoveToDateFolders;
        int count = 0;
        for (const auto &photo : photos) {
            if (count >= maxPerRule)
                break;
            // The motion half of a Live Photo follows its still.
            if (photo.isLivePhotoVideo || photo.isArchived || !photo.isOwn || done.contains(photo.fileId))
                continue;
            if (!rule.includesExisting && photo.arrivedAt < rule.createdAt)
                continue;
            if (!isInFolder(photo.path, rule.folder, move ? false : rule.includeSubfolders))
                continue;
            Step step;
            step.ruleId = rule.id;
            step.fileId = photo.fileId;
            step.path = photo.path;
            step.etag = photo.etag;
            if (move) {
                if (moved.contains(photo.fileId))
                    continue;
                const QString target = dateFolder(rule.folder, rule.pattern, photo.time, photo.offset);
                const QString name = photo.path.section(u'/', -1);
                step.destination = target + u'/' + name;
                if (step.destination == photo.path)
                    continue;
                moved.insert(photo.fileId);
                steps.append(step);
                ++count;
                if (photo.livePhotoPeer) {
                    const Photo *peer = byId.value(*photo.livePhotoPeer);
                    if (peer && peer->isLivePhotoVideo && isInFolder(peer->path, rule.folder, false) && !moved.contains(peer->fileId)) {
                        Step video = step;
                        video.fileId = peer->fileId;
                        video.path = peer->path;
                        video.etag = peer->etag;
                        video.destination = target + u'/' + peer->path.section(u'/', -1);
                        moved.insert(peer->fileId);
                        steps.append(video);
                    }
                }
            } else {
                if (members.contains(photo.fileId))
                    continue;
                step.album = rule.album.trimmed();
                steps.append(step);
                ++count;
            }
        }
    }
    return steps;
}

} // namespace FolderRulePlanner

namespace FolderRuleLease {

/// Foundation's reference date in Unix seconds.
static constexpr double referenceDate = 978'307'200;

bool canAcquire(const QByteArray &json, const QString &holder, double now, QString *heldBy)
{
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    if (object.isEmpty())
        return true;
    const double expiresAt = object.value(u"expiresAt").toDouble() + referenceDate;
    if (object.value(u"holder").toString() == holder || expiresAt <= now)
        return true;
    if (heldBy)
        *heldBy = object.value(u"device").toString();
    return false;
}

QByteArray make(const QString &holder, const QString &device, double now)
{
    return QJsonDocument(QJsonObject{{u"holder"_s, holder}, {u"device"_s, device}, {u"expiresAt"_s, now + duration - referenceDate}})
        .toJson(QJsonDocument::Compact);
}

} // namespace FolderRuleLease

} // namespace ncp::domain
