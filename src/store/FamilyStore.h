// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the family features keep in the account database (Apple §16.7.2, §16.7.3): the family library's decisions
// (table `familyDecision`, migration 10), the candidates for suggestions, the named people to choose members from, and
// the photos of a prompt's week. The family options (folder, members, move or copy) are per account and per device, in
// `syncState` under `family.*` keys.
// Ported from photos-apple: PhotosStore/Queries/FamilyStore.swift.

#pragma once

#include "AccountStore.h"
#include "domain/FamilySuggestions.h"

#include <QDateTime>

namespace ncp::store {

class FamilyStore
{
public:
    explicit FamilyStore(AccountStore &store)
        : m_store(store)
    {
    }

    /// What the user did with a suggested photo; such a photo is never suggested again.
    enum class Decision { Moved, Copied, Dismissed };
    static QString decisionName(Decision decision);

    /// Migration 10 (delight-b): the decisions table.
    static void createTables(Database &db);

    QSet<FileId> decidedFileIds();
    void record(Decision decision, const QList<FileId> &fileIds, const QDateTime &at = QDateTime::currentDateTimeUtc());
    /// Forgets every decision (the user chose another family folder).
    void forgetDecisions();
    /// "Suggest Dismissed Photos Again".
    void forgetDismissed();
    int decisionCount(Decision decision);

    struct Day
    {
        QDateTime start;
        QDateTime end;
    };
    /// The user's own photos and videos that could be suggested: own storage, outside the family folder and the excluded
    /// folders, not archived, no Live Photo motion parts; only those with one of `members` in them or taken within one
    /// of `days`. Each comes with the named people in it.
    std::vector<domain::FamilyCandidate> candidates(const QStringList &members, const QList<Day> &days,
                                                    const QString &familyFolder, const QStringList &excludedFolders);
    /// The photos the index has of a folder (its newest `limit`), for the "same day and place" rule.
    std::vector<domain::FamilyFolderMoment> folderMoments(const QString &folder, int limit = 1000);
    /// The named people (Recognize), most photos first.
    QList<std::pair<QString, int>> namedPeople();
    /// The user's own photos and videos taken within [start, end), newest first (at most 2000).
    std::vector<MediaItem> photosTaken(const QDateTime &start, const QDateTime &end, const QStringList &excludedFolders);
    /// The Live Photo motion parts of photos (file id of the photo → the motion part's path).
    QHash<FileId, QString> livePhotoVideos(const QList<FileId> &fileIds);

    /// `LIKE` pattern of everything below a folder ("/Family" → "/Family/%"), with `\` escaping.
    static QString likePrefix(const QString &folder);

private:
    AccountStore &m_store;
};

} // namespace ncp::store
