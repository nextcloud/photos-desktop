// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BatchFixes.h"

#include "domain/BatchRename.h"
#include "store/Outbox.h"

#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcBatchFixes, "ncp.ui.batchfixes")

using namespace Qt::StringLiterals;

namespace ncp::ui {

BatchFixes::BatchFixes(QObject *parent)
    : QObject(parent)
{
}

void BatchFixes::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    m_undo.clear();
    Q_EMIT sessionChanged();
    Q_EMIT undoChanged();
}

QStringList BatchFixes::tokens() const
{
    return domain::BatchRename::tokens();
}

std::vector<BatchFixes::Planned> BatchFixes::plan(const QVariantList &fileIds, const QString &pattern, int start)
{
    std::vector<Planned> result;
    if (!m_session)
        return result;
    QList<FileId> ids;
    for (const auto &id : fileIds)
        ids.append(id.toLongLong());
    auto &store = m_session->store();
    QList<domain::BatchRename::File> files;
    QHash<FileId, MediaItem> items;
    QSet<QString> folders;
    for (auto &item : store.items(ids)) {
        // Own files that may be renamed; the motion half of a Live Photo follows its still.
        if (!item.isOwnStorage() || !item.permissions.canRename() || item.isLivePhotoVideo)
            continue;
        files.append({item.fileId, item.name, item.directory(), item.timestamp(), item.captureOffset, item.place, item.placeCountry});
        folders.insert(item.directory());
        items.insert(item.fileId, item);
    }
    // The other files' names in those folders.
    QHash<QString, QSet<QString>> existing;
    for (const auto &folder : folders) {
        const QString prefix = folder == u"/" ? folder : folder + u'/';
        auto s = store.db().prepare(u"SELECT name FROM media WHERE substr(path, 1, ?) = ? AND instr(substr(path, ? + 1), '/') = 0"_s);
        s.bindAll({qint64(prefix.size()), prefix, qint64(prefix.size())});
        while (s.step())
            existing[folder].insert(s.text(0));
    }
    const auto names = domain::BatchRename::names(pattern, files, start, existing);
    // In the selection's order.
    for (const auto &id : ids) {
        if (!items.contains(id))
            continue;
        result.push_back({items.value(id), names.value(id)});
    }
    return result;
}

QVariantList BatchFixes::renamePreview(const QVariantList &fileIds, const QString &pattern, int start)
{
    QVariantList list;
    try {
        for (const auto &planned : plan(fileIds, pattern, start)) {
            list.append(QVariantMap{{u"fileId"_s, planned.item.fileId},
                                    {u"oldName"_s, planned.item.name},
                                    {u"newName"_s, planned.newName},
                                    {u"changed"_s, planned.newName != planned.item.name}});
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcBatchFixes) << error.message();
    }
    return list;
}

void BatchFixes::move(const MediaItem &item, const QString &destination)
{
    store::PendingOperation op;
    op.kind = store::PendingOperation::Kind::Move;
    op.fileId = item.fileId;
    op.path = item.path;
    op.etag = item.etag;
    op.payload[u"destination"_s] = destination;
    auto &store = m_session->store();
    store::OutboxQueue::enqueue(store, op);
    // The name shows at once (the move updates the path; the next sync confirms both).
    store.db().run(u"UPDATE media SET name = ? WHERE fileId = ?"_s, {destination.section(u'/', -1), item.fileId});
}

int BatchFixes::rename(const QVariantList &fileIds, const QString &pattern, int start)
{
    if (!m_session)
        return 0;
    QList<std::pair<FileId, QString>> undo;
    try {
        auto &store = m_session->store();
        for (const auto &planned : plan(fileIds, pattern, start)) {
            if (planned.newName == planned.item.name)
                continue;
            const QString folder = planned.item.directory();
            const QString destination = (folder == u"/" ? QString() : folder) + u'/' + planned.newName;
            move(planned.item, destination);
            undo.append({planned.item.fileId, planned.item.path});
            // A Live Photo's video gets the same name with its own extension.
            if (planned.item.livePhotoPeer) {
                if (const auto peer = store.item(*planned.item.livePhotoPeer); peer && peer->directory() == folder) {
                    const QString ext = domain::BatchRename::extension(peer->name);
                    const QString base = domain::BatchRename::baseName(planned.newName);
                    move(*peer, (folder == u"/" ? QString() : folder) + u'/' + (ext.isEmpty() ? base : base + u'.' + ext));
                    undo.append({peer->fileId, peer->path});
                }
            }
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
    }
    if (undo.isEmpty())
        return 0;
    m_undo = undo;
    Q_EMIT undoChanged();
    Q_EMIT m_session->outboxRunRequested();
    int files = 0;
    for (const auto &entry : undo)
        files += entry.first ? 1 : 0;
    Q_EMIT changed(tr("Renamed %n item(s).", nullptr, files));
    return files;
}

void BatchFixes::undoRename()
{
    if (!m_session || m_undo.isEmpty())
        return;
    const auto undo = m_undo;
    m_undo.clear();
    Q_EMIT undoChanged();
    try {
        for (const auto &[fileId, previous] : undo) {
            const auto item = m_session->store().item(fileId);
            if (item && item->path != previous)
                move(*item, previous);
        }
    } catch (const store::SqlError &error) {
        Q_EMIT changed(error.message());
        return;
    }
    Q_EMIT m_session->outboxRunRequested();
    Q_EMIT changed(tr("Undone."));
}

QVariantList BatchFixes::placeCandidates(const QVariantList &fileIds, int limit)
{
    QVariantList list;
    if (!m_session)
        return list;
    QList<FileId> ids;
    for (const auto &id : fileIds)
        ids.append(id.toLongLong());
    QSet<FileId> seen;
    auto add = [&](const MediaItem &item, bool inSelection) {
        if (!item.hasLocation() || seen.contains(item.fileId) || list.size() >= limit)
            return;
        seen.insert(item.fileId);
        list.append(QVariantMap{{u"fileId"_s, item.fileId},
                                {u"name"_s, item.name},
                                {u"etag"_s, item.etag},
                                {u"latitude"_s, *item.latitude},
                                {u"longitude"_s, *item.longitude},
                                {u"place"_s, item.place},
                                {u"inSelection"_s, inSelection}});
    };
    try {
        auto &store = m_session->store();
        for (const auto &item : store.items(ids))
            add(item, true);
        auto s = store.db().prepare(u"SELECT fileId FROM media WHERE latitude IS NOT NULL AND longitude IS NOT NULL AND isArchived = 0 "
                                    u"AND isLivePhotoVideo = 0 AND NOT (latitude = 0 AND longitude = 0) "
                                    u"ORDER BY coalesce(capturedAt, modifiedAt) DESC LIMIT ?"_s);
        s.bind(1, qint64(limit));
        QList<FileId> recent;
        while (s.step())
            recent.append(s.int64(0));
        for (const auto &item : store.items(recent))
            add(item, false);
    } catch (const store::SqlError &error) {
        qCWarning(lcBatchFixes) << error.message();
    }
    return list;
}

} // namespace ncp::ui
