// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BatchFixes.h"

#include "core/BatchRenameService.h"
#include "domain/BatchRename.h"
#include "store/IndexQueries.h"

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

namespace {
QList<FileId> idsOf(const QVariantList &fileIds)
{
    QList<FileId> ids;
    for (const auto &id : fileIds)
        ids.append(id.toLongLong());
    return ids;
}
} // namespace

QVariantList BatchFixes::renamePreview(const QVariantList &fileIds, const QString &pattern, int start)
{
    QVariantList list;
    if (!m_session)
        return list;
    try {
        for (const auto &planned : core::BatchRenameService(m_session->store()).plan(idsOf(fileIds), pattern, start)) {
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

int BatchFixes::rename(const QVariantList &fileIds, const QString &pattern, int start)
{
    if (!m_session)
        return 0;
    QString error;
    const auto undo = core::BatchRenameService(m_session->store()).rename(idsOf(fileIds), pattern, start, &error);
    if (!error.isEmpty())
        Q_EMIT changed(error);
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
        core::BatchRenameService(m_session->store()).undo(undo);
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
    const QList<FileId> ids = idsOf(fileIds);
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
        const auto recent = store::IndexQueries::recentLocatedIds(store.db(), limit);
        for (const auto &item : store.items(recent))
            add(item, false);
    } catch (const store::SqlError &error) {
        qCWarning(lcBatchFixes) << error.message();
    }
    return list;
}

} // namespace ncp::ui
