// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The manual upload queue of an account (SPEC §7.16, "Uploads resume after a restart"): one row per file that is still
// to be sent or that failed (`uploadJob`, migration 12). A row is written when the file is queued, becomes `failed`
// with the error when its upload fails, and goes when the file is on the server (the album add is in the outbox by
// then), when the user cancels it or clears it from the transfers list. What is left after a quit or a crash is read
// again when the account's session opens.

#pragma once

#include "AccountStore.h"

#include <vector>

namespace ncp::store {

class UploadQueueStore
{
public:
    explicit UploadQueueStore(Database &db) : m_db(db) {}

    static void createTables(Database &db);

    struct Row
    {
        qint64 id = 0;
        QString localPath;
        QString name;
        /// The folder on the server the file goes into.
        QString folder;
        /// The album it is added to after the upload; empty for none.
        QString albumId;
        QString albumTitle;
        qint64 size = 0;
        bool failed = false;
        QString error;
    };

    /// Queues files (one transaction); fills in the rows' ids.
    void add(std::vector<Row> &rows);
    /// Every row, oldest first.
    std::vector<Row> all();
    void setFailed(qint64 id, const QString &error);
    void setWaiting(qint64 id);
    void remove(const QList<qint64> &ids);

private:
    Database &m_db;
};

} // namespace ncp::store
