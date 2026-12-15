// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BatchRenameService.h"

#include "domain/BatchRename.h"
#include "store/IndexQueries.h"

namespace ncp::core {

std::vector<BatchRenameService::Planned> BatchRenameService::plan(const QList<FileId> &fileIds, const QString &pattern,
                                                                  int start)
{
    std::vector<Planned> result;
    QList<domain::BatchRename::File> files;
    QHash<FileId, MediaItem> items;
    QSet<QString> folders;
    for (auto &item : m_store.items(fileIds)) {
        // Own files that may be renamed; the motion half of a Live Photo follows its still.
        if (!item.isOwnStorage() || !item.permissions.canRename() || item.isLivePhotoVideo)
            continue;
        files.append({item.fileId, item.name, item.directory(), item.timestamp(), item.captureOffset, item.place,
                      item.placeCountry});
        folders.insert(item.directory());
        items.insert(item.fileId, item);
    }
    // The other files' names in those folders.
    const auto existing = store::IndexQueries::namesInFolders(m_store.db(), folders);
    const auto names = domain::BatchRename::names(pattern, files, start, existing);
    // In the selection's order.
    for (const auto &id : fileIds) {
        if (!items.contains(id))
            continue;
        result.push_back({items.value(id), names.value(id)});
    }
    return result;
}

BatchRenameService::Undo BatchRenameService::rename(const QList<FileId> &fileIds, const QString &pattern, int start,
                                                    QString *error)
{
    Undo undo;
    try {
        for (const auto &planned : plan(fileIds, pattern, start)) {
            if (planned.newName == planned.item.name)
                continue;
            const QString folder = planned.item.directory();
            const QString destination = (folder == u"/" ? QString() : folder) + u'/' + planned.newName;
            store::IndexQueries::queueRename(m_store, planned.item, destination);
            undo.append({planned.item.fileId, planned.item.path});
            // A Live Photo's video gets the same name with its own extension.
            if (planned.item.livePhotoPeer) {
                if (const auto peer = m_store.item(*planned.item.livePhotoPeer); peer && peer->directory() == folder) {
                    const QString ext = domain::BatchRename::extension(peer->name);
                    const QString base = domain::BatchRename::baseName(planned.newName);
                    store::IndexQueries::queueRename(m_store, *peer,
                                                     (folder == u"/" ? QString() : folder) + u'/' +
                                                         (ext.isEmpty() ? base : base + u'.' + ext));
                    undo.append({peer->fileId, peer->path});
                }
            }
        }
    } catch (const store::SqlError &failure) {
        if (error)
            *error = failure.message();
    }
    return undo;
}

void BatchRenameService::undo(const Undo &undo)
{
    for (const auto &[fileId, previous] : undo) {
        const auto item = m_store.item(fileId);
        if (item && item->path != previous)
            store::IndexQueries::queueRename(m_store, *item, previous);
    }
}

} // namespace ncp::core
