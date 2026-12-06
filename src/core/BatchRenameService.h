// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Rename… for a selection (SPEC-2026-11-27 §7.1 row §16.4.2, Apple §16.4.2): plans the new names from a pattern
// (`domain::BatchRename`), queues one MOVE per file in the outbox with the name changed in the index at once (SPEC
// §4.2.4), gives a Live Photo's video the same name, and keeps what Undo needs. Works on the account's writer
// connection (the session's store); the caller asks the outbox to run.

#pragma once

#include "model/Model.h"
#include "store/AccountStore.h"

#include <QList>
#include <QString>

#include <utility>
#include <vector>

namespace ncp::core {

class BatchRenameService
{
public:
    explicit BatchRenameService(store::AccountStore &store) : m_store(store) {}

    struct Planned
    {
        MediaItem item;
        QString newName;
    };
    /// fileId → the path before the rename.
    using Undo = QList<std::pair<FileId, QString>>;

    /// The new names in the selection's order; only own files that may be renamed (the motion half of a Live Photo
    /// follows its still). Throws `store::SqlError`.
    std::vector<Planned> plan(const QList<FileId> &fileIds, const QString &pattern, int start);
    /// Queues the renames. Returns what was moved (stills and Live Photo videos); when the store fails part-way,
    /// `error` gets the message and what was queued until then is returned.
    Undo rename(const QList<FileId> &fileIds, const QString &pattern, int start, QString *error = nullptr);
    /// Queues moves back to the previous paths (files that are there already are left). Throws `store::SqlError`.
    void undo(const Undo &undo);

private:
    store::AccountStore &m_store;
};

} // namespace ncp::core
