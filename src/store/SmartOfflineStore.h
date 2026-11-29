// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: what smart offline keeps (SPEC §7.19, Apple §15.8.1): one row per kept file (`smartOfflineFile`,
// migration 11), and the candidates a pass ranks: photos a reason of CacheImportance may apply to (recent, favourite, the
// coming days' "On this day", in an album opened lately, viewed lately, a cover, key photo, memory cover or face) that the
// library shows (no Live Photo video, not archived) and no offline album keeps already. Albums opened come from
// d8-quality's `cacheAlbumOpened`. The files live in the account's SmartOffline folder, outside the caches.
// Ported from photos-apple: PhotosStore/Queries/SmartOfflineStore.swift.

#pragma once

#include "AccountStore.h"
#include "domain/SmartOffline.h"

#include <QDateTime>
#include <QHash>

namespace ncp::store {

class SmartOfflineStore
{
public:
    explicit SmartOfflineStore(Database &db)
        : m_db(db)
    {
    }

    static void createTables(Database &db);

    struct Row
    {
        FileId fileId = 0;
        QString etag;
        domain::SmartOffline::Quality quality = domain::SmartOffline::Quality::Screen;
        /// The file's name in the SmartOffline folder.
        QString localPath;
        qint64 bytes = 0;
        double keptAt = 0;
        domain::SmartOffline::Reason reason = domain::SmartOffline::Reason::Recent;
    };

    std::vector<domain::SmartOffline::Candidate> candidates(const QDateTime &now = QDateTime::currentDateTimeUtc());
    /// The current ETags of these files, for those the library still shows.
    QHash<FileId, QString> present(const QList<FileId> &fileIds);
    std::vector<Row> kept();
    void insert(const Row &row);
    void updateReasons(const QHash<FileId, domain::SmartOffline::Reason> &reasons);
    void remove(const QList<FileId> &fileIds);
    void removeAll();

    struct Summary
    {
        int count = 0;
        qint64 bytes = 0;
        /// The oldest photo kept because it is recent.
        std::optional<double> recentSince;
        int favorites = 0;
        int onThisDay = 0;
        int albums = 0;
    };
    Summary summary();

private:
    Database &m_db;
};

} // namespace ncp::store
