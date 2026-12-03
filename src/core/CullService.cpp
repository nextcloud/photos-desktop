// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CullService.h"

#include "net/LabelsApi.h"
#include "store/CullStore.h"
#include "store/DiscoverStore.h"
#include "store/Outbox.h"
#include "store/Sqlite.h"

#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

Q_LOGGING_CATEGORY(lcCull, "ncp.cull")

using namespace Qt::StringLiterals;

namespace ncp::core {

using domain::CullFlag;
using domain::CullMark;
namespace CullTags = domain::CullTags;

namespace {
/// Marks from the import window whose files never reached the server are dropped after this many days.
constexpr double pendingLifetimeDays = 30;
} // namespace

CullService *CullService::of(Session *session)
{
    if (!session)
        return nullptr;
    if (auto *existing = session->findChild<CullService *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    return new CullService(session);
}

CullService::CullService(Session *session)
    : QObject(session)
    , m_session(session)
{
    m_reloadTimer.setSingleShot(true);
    connect(&m_reloadTimer, &QTimer::timeout, this, &CullService::reload);
    m_pendingTimer.setInterval(20'000);
    connect(&m_pendingTimer, &QTimer::timeout, this, &CullService::applyPendingMarks);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (!m_session || path != m_session->databasePath())
                    return;
                if (tables.contains(u"tagItem"_s) || tables.contains(u"tag"_s))
                    m_reloadTimer.start(80);
                if (tables.contains(u"backupFile"_s) && m_pendingTimer.isActive())
                    QTimer::singleShot(1500, this, &CullService::applyPendingMarks);
            });
    reload();
    try {
        store::CullStore(session->store()).prunePendingMarks(pendingLifetimeDays);
        if (!store::CullStore(session->store()).pendingMarks().empty())
            m_pendingTimer.start();
    } catch (const store::SqlError &error) {
        qCWarning(lcCull) << error.message();
    }
}

CullMark CullService::mark(FileId fileId) const
{
    const auto overlay = m_overlay.constFind(fileId);
    if (overlay != m_overlay.cend())
        return *overlay;
    return m_marks.value(fileId);
}

QString CullService::tagList()
{
    return CullTags::allNames().join(u", "_s);
}

void CullService::reload()
{
    if (!m_session)
        return;
    if (m_loading) {
        m_loadAgain = true;
        return;
    }
    m_loading = true;
    const QString path = m_session->databasePath();
    QtConcurrent::run([path]() -> QHash<FileId, CullMark> {
        try {
            store::AccountStore db(path, store::Database::Mode::ReadOnly);
            return store::CullStore(db).marks();
        } catch (const store::SqlError &error) {
            qCWarning(lcCull) << "marks:" << error.message();
            return {};
        }
    }).then(this, [this](const QHash<FileId, CullMark> &marks) {
        m_loading = false;
        m_marks = marks;
        // What the index shows now no longer needs the overlay.
        for (auto it = m_overlay.begin(); it != m_overlay.end();) {
            if (m_marks.value(it.key()) == it.value())
                it = m_overlay.erase(it);
            else
                ++it;
        }
        ++m_revision;
        Q_EMIT marksChanged();
        if (m_loadAgain) {
            m_loadAgain = false;
            reload();
        }
    });
}

void CullService::apply(const QList<FileId> &fileIds, const domain::CullCommand &command)
{
    if (fileIds.isEmpty())
        return;
    QHash<FileId, CullMark> targets;
    for (const auto id : fileIds)
        targets.insert(id, command.applied(mark(id)));
    setMarks(targets);
    // The confirmation in the middle (Apple §15.2).
    QString text;
    if (command.kind == domain::CullCommand::Kind::Rate) {
        text = command.stars == 0 ? tr("No Rating")
                                  : CullTags::ratingName(command.stars) + u"  "_s + tr("%n Star(s)", "", command.stars);
    } else {
        switch (command.flag) {
        case CullFlag::Pick:
            text = tr("Pick");
            break;
        case CullFlag::Reject:
            text = tr("Rejected");
            break;
        case CullFlag::None:
            text = tr("Unflagged");
            break;
        }
    }
    if (fileIds.size() > 1)
        text = tr("%n photo(s): %1", "", int(fileIds.size())).arg(text);
    Q_EMIT feedback(text);
}

void CullService::setMarks(const QHash<FileId, CullMark> &marks, bool undoable)
{
    queueMarks(marks, undoable, {});
}

bool CullService::queueMarks(const QHash<FileId, CullMark> &marks, bool undoable, const PendingKeys &pending)
{
    if (!m_session || marks.isEmpty())
        return false;
    if (!m_session->features().has(ServerFeature::Systemtags)) {
        // Import-window marks wait quietly (the server's features may not be known yet).
        if (pending.isEmpty())
            Q_EMIT m_session->message(
                tr("Ratings and flags are kept as collaborative tags, which this server does not offer."));
        return false;
    }
    if (undoable) {
        UndoStep step;
        for (auto it = marks.cbegin(); it != marks.cend(); ++it) {
            const CullMark before = mark(it.key());
            step.before.insert(it.key(), before);
            step.flag = step.flag || before.flag != it.value().flag;
        }
        m_undo.push_back(std::move(step));
        if (m_undo.size() > 50)
            m_undo.erase(m_undo.begin());
        Q_EMIT undoChanged();
    }
    for (auto it = marks.cbegin(); it != marks.cend(); ++it)
        m_overlay.insert(it.key(), it.value());
    ++m_revision;
    Q_EMIT marksChanged();
    for (const auto &key : pending)
        m_pendingQueued.insert(key);
    m_queue.push_back({marks, pending});
    processQueue();
    return true;
}

void CullService::requestDone(const PendingKeys &pending, bool queued)
{
    for (const auto &key : pending)
        m_pendingQueued.remove(key);
    if (!queued || pending.isEmpty() || !m_session)
        return;
    try {
        store::CullStore cull(m_session->store());
        for (const auto &[sourceId, relativePath] : pending)
            cull.removePendingMark(sourceId, relativePath);
    } catch (const store::SqlError &error) {
        qCWarning(lcCull) << error.message();
    }
}

QString CullService::undoText() const
{
    if (m_undo.empty())
        return tr("Undo Rating");
    return m_undo.back().flag ? tr("Undo Flag") : tr("Undo Rating");
}

void CullService::undo()
{
    if (m_undo.empty())
        return;
    const auto step = m_undo.back();
    m_undo.pop_back();
    Q_EMIT undoChanged();
    setMarks(step.before, false);
    Q_EMIT feedback(step.flag ? tr("Flag undone") : tr("Rating undone"));
}

void CullService::processQueue()
{
    while (m_session && !m_queue.empty() && !m_creatingTags) {
        const auto &marks = m_queue.front().marks;
        QStringList missing;
        try {
            store::CullStore cull(m_session->store());
            const auto current = cull.cullingTags(marks.keys());
            const auto known = cull.knownTags();
            for (auto it = marks.cbegin(); it != marks.cend(); ++it) {
                QStringList names;
                for (const auto &tag : current.value(it.key()))
                    names << tag.second;
                for (const auto &meaning : CullTags::changes(names, it.value()).add) {
                    const QString name = CullTags::name(meaning).value_or(QString());
                    if (!name.isEmpty() && !known.contains(name) && !missing.contains(name))
                        missing << name;
                }
            }
        } catch (const store::SqlError &error) {
            Q_EMIT m_session->message(error.message());
            const auto failed = m_queue.front();
            m_queue.pop_front();
            requestDone(failed.pending, false);
            continue;
        }
        if (missing.isEmpty()) {
            const auto request = m_queue.front();
            m_queue.pop_front();
            requestDone(request.pending, enqueue(request.marks));
            continue;
        }
        // Created on first use through the stock tags API (an existing tag of that name in another case is reused).
        m_creatingTags = true;
        const auto connection = m_session->connection();
        const QString path = m_session->databasePath();
        QtConcurrent::run([connection, path, missing]() -> QString {
            try {
                const net::LabelsApi api(connection);
                store::AccountStore db(path);
                for (const auto &name : missing) {
                    const auto tag = api.createTag(name);
                    store::DiscoverStore(db).mergeTags(
                        {{tag.id, tag.name, tag.isUserVisible, tag.isUserAssignable, tag.canAssign, 0, {}, tag.color}});
                    qCInfo(lcCull) << "created culling tag" << name << tag.id;
                }
            } catch (const net::NetworkError &error) {
                if (error.kind() == net::NetworkError::Kind::Forbidden)
                    return u"forbidden"_s;
                return error.description();
            } catch (const store::SqlError &error) {
                return error.message();
            }
            return {};
        }).then(this, [this](const QString &error) {
            m_creatingTags = false;
            if (!error.isEmpty()) {
                // Nothing of this request reaches the server: the marks go back to what the index has. Marks of the
                // import window stay pending for another try (and say so only once).
                bool fromImport = false;
                if (!m_queue.empty()) {
                    const auto failed = m_queue.front();
                    for (const auto id : failed.marks.keys())
                        m_overlay.remove(id);
                    m_queue.pop_front();
                    requestDone(failed.pending, false);
                    fromImport = !failed.pending.isEmpty();
                }
                ++m_revision;
                Q_EMIT marksChanged();
                const bool quiet = fromImport && std::exchange(m_pendingFailureShown, true);
                if (m_session && !quiet) {
                    if (error == u"forbidden")
                        Q_EMIT m_session->message(tr("Only administrators can create tags on this server. Ask an "
                                                     "administrator to create the tags %1; ratings and flags work then.")
                                                      .arg(tagList()));
                    else
                        Q_EMIT m_session->message(tr("Couldn't create the rating tags: %1").arg(error));
                }
            }
            processQueue();
        });
        return;
    }
}

bool CullService::enqueue(const QHash<FileId, CullMark> &marks)
{
    try {
        auto &db = m_session->store();
        store::CullStore cull(db);
        const auto current = cull.cullingTags(marks.keys());
        const auto known = cull.knownTags();
        for (auto it = marks.cbegin(); it != marks.cend(); ++it) {
            const auto tags = current.value(it.key());
            QStringList names;
            for (const auto &tag : tags)
                names << tag.second;
            const auto change = CullTags::changes(names, it.value());
            // Only the tags that differ are changed; a file has at most one rating tag afterwards.
            for (const auto &tag : tags) {
                if (!change.remove.contains(tag.second))
                    continue;
                store::PendingOperation op;
                op.kind = store::PendingOperation::Kind::TagUnassign;
                op.fileId = it.key();
                op.payload[u"tagId"_s] = tag.first;
                op.payload[u"tagName"_s] = tag.second;
                op.payload[u"userVisible"_s] = true;
                op.payload[u"userAssignable"_s] = true;
                op.payload[u"canAssign"_s] = true;
                store::OutboxQueue::enqueue(db, op);
            }
            for (const auto &meaning : change.add) {
                const auto tag = known.value(CullTags::name(meaning).value_or(QString()));
                if (tag.id == 0)
                    continue;
                store::PendingOperation op;
                op.kind = store::PendingOperation::Kind::TagAssign;
                op.fileId = it.key();
                op.payload[u"tagId"_s] = tag.id;
                op.payload[u"tagName"_s] = tag.name;
                op.payload[u"userVisible"_s] = tag.isUserVisible;
                op.payload[u"userAssignable"_s] = tag.isUserAssignable;
                op.payload[u"canAssign"_s] = tag.canAssign;
                store::OutboxQueue::enqueue(db, op);
            }
        }
    } catch (const store::SqlError &error) {
        Q_EMIT m_session->message(error.message());
        return false;
    }
    Q_EMIT m_session->outboxRunRequested();
    return true;
}

QList<FileId> CullService::rejectedFiles()
{
    if (!m_session)
        return {};
    try {
        return store::CullStore(m_session->store()).items(domain::CullFilter{domain::CullFilter::Kind::Rejected});
    } catch (const store::SqlError &error) {
        qCWarning(lcCull) << error.message();
        return {};
    }
}

// MARK: - The import window

QString CullService::importSource(const QString &deviceId)
{
    // As the backup engine names a device's ledger rows.
    return deviceId.startsWith(u"device:") ? deviceId : u"device:"_s + deviceId;
}

void CullService::setImportMark(const QString &deviceId, const QString &relativePath, const CullMark &mark)
{
    if (!m_session)
        return;
    const QString source = importSource(deviceId);
    if (mark.isEmpty())
        m_importMarks.remove(source + u'\n' + relativePath);
    else
        m_importMarks.insert(source + u'\n' + relativePath, mark);
    try {
        store::CullStore(m_session->store()).setPendingMark(source, relativePath, mark);
    } catch (const store::SqlError &error) {
        qCWarning(lcCull) << error.message();
    }
    if (!mark.isEmpty() && !m_pendingTimer.isActive())
        m_pendingTimer.start();
    ++m_revision;
    Q_EMIT marksChanged();
}

CullMark CullService::importMark(const QString &deviceId, const QString &relativePath) const
{
    return m_importMarks.value(importSource(deviceId) + u'\n' + relativePath);
}

void CullService::applyPendingMarks()
{
    if (!m_session)
        return;
    try {
        store::CullStore cull(m_session->store());
        const auto pending = cull.pendingMarks();
        if (pending.empty()) {
            m_pendingTimer.stop();
            return;
        }
        QHash<FileId, CullMark> targets;
        PendingKeys keys;
        for (const auto &p : pending) {
            const std::pair key{p.sourceId, p.relativePath};
            if (m_pendingQueued.contains(key))
                continue;
            const auto fileId = cull.uploadedFile(p.sourceId, p.relativePath);
            if (!fileId || !m_session->store().item(*fileId))
                continue;
            targets.insert(*fileId, p.mark);
            keys.append(key);
        }
        // Removed from the store only once their tag operations are queued (requestDone).
        if (!targets.isEmpty()) {
            qCInfo(lcCull) << "applying" << targets.size() << "marks from the import window";
            queueMarks(targets, false, keys);
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcCull) << error.message();
    }
}

} // namespace ncp::core
