// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Folder rules (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.4): automations that run after each sync on this device. A
// rule watches a folder; photos uploaded into it after the rule was made (or also those already there) are moved into
// Year/Month subfolders of it, or added to an album (created when missing). A photo is handled once per rule: taken out
// of the album again, it stays out. At most 500 photos per rule and run. Pure: the runner reads the index, holds the
// lease, performs the steps through the outbox and records them.
// Ported in spirit from photos-apple: PhotosDomain/Organize/FolderRulePlanner.swift,
// PhotosModel/Organize/FolderRules.swift (the desktop's rules are a folder and an action instead of smart-album
// conditions).

#pragma once

#include "model/Model.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>

#include <optional>

namespace ncp::domain {

struct FolderRule
{
    enum class Action { MoveToDateFolders, AddToAlbum };

    QString id;
    QString name;
    bool enabled = true;
    /// The watched folder (`/Photos/Inbox`), from the user's root.
    QString folder;
    /// Also photos in folders below it (album rules only: a move rule takes only the folder's own photos, never
    /// those already sorted into its date folders).
    bool includeSubfolders = false;
    Action action = Action::MoveToDateFolders;
    /// The album's title (AddToAlbum).
    QString album;
    /// Date folders below the watched folder (MoveToDateFolders): `{year}/{month}`, `{year}/{year}-{month}`,
    /// `{year}/{month}/{day}`.
    QString pattern = QStringLiteral("{year}/{month}");
    /// Also act on photos that were there before the rule was made.
    bool includesExisting = false;
    double createdAt = 0;

    /// Enabled, with a folder and a complete action.
    bool isRunnable() const;
    QString actionName() const;
    static std::optional<Action> actionFromName(const QString &name);
    QJsonObject toJson() const;
    static FolderRule fromJson(const QJsonObject &json);
    bool operator==(const FolderRule &) const = default;
};

namespace FolderRulePlanner {

/// The most photos one rule acts on in a run; the rest follow in the next runs.
inline constexpr int maxPerRun = 500;
/// Runs at most this often after syncs ("Run Rules Now" forces one).
inline constexpr double minimumInterval = 120;

/// What the planner needs of a photo of the index.
struct Photo
{
    FileId fileId = 0;
    QString path;
    QString etag;
    double time = 0;
    std::optional<int> offset;
    /// When it arrived on the server (upload time, else modification time).
    double arrivedAt = 0;
    bool isArchived = false;
    bool isLivePhotoVideo = false;
    bool isOwn = true;
    std::optional<FileId> livePhotoPeer;
};

struct Step
{
    QString ruleId;
    FileId fileId = 0;
    QString path;
    QString etag;
    /// The new path (MoveToDateFolders).
    QString destination;
    /// The album's title (AddToAlbum).
    QString album;
};

/// The steps of one run. `handled` are the file ids each rule acted on before; `albumMembers` the file ids of each
/// album by lower-case title (a photo already in the album is not added again).
QList<Step> plan(const QList<FolderRule> &rules, const QList<Photo> &photos, const QHash<QString, QSet<FileId>> &handled,
                 const QHash<QString, QSet<FileId>> &albumMembers, int maxPerRule = maxPerRun);

/// Whether `path` lies in `folder` (directly, or below it with `includeSubfolders`). `/Photos/Cam` does not contain
/// `/Photos/Camera/x.jpg`.
bool isInFolder(const QString &path, const QString &folder, bool includeSubfolders);
/// The date folder of a photo below `folder`: `{year}`, `{month}`, `{day}` of the recorded time (in the photo's own
/// offset, else this computer's time zone).
QString dateFolder(const QString &folder, const QString &pattern, double time, std::optional<int> offset);

} // namespace FolderRulePlanner

/// One device at a time (Apple §16.4.4): the lease `/.nextcloud-photos/folder-rules.lock` in the user's files, the
/// Apple app's format (`holder`, `device`, `expiresAt` in Foundation's default date: seconds since 2001-01-01 UTC).
namespace FolderRuleLease {
inline constexpr double duration = 10 * 60;
inline const QString path = QStringLiteral("/.nextcloud-photos/folder-rules.lock");
/// Whether `holder` may take the lease described by `json` (none, its own, or expired); `heldBy` names the device.
bool canAcquire(const QByteArray &json, const QString &holder, double now, QString *heldBy = nullptr);
QByteArray make(const QString &holder, const QString &device, double now);
} // namespace FolderRuleLease

} // namespace ncp::domain
