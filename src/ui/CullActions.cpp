// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CullActions.h"

#include "CullModelsShared.h"

#include <QSettings>

using namespace Qt::StringLiterals;

namespace ncp::ui {

using domain::CullFlag;
using domain::CullMark;

using namespace CullModelsShared;

namespace {

QList<FileId> toIds(const QVariantList &list)
{
    QList<FileId> ids;
    for (const auto &value : list) {
        const qint64 id = value.toLongLong();
        if (id > 0 && !ids.contains(id))
            ids.append(id);
    }
    return ids;
}

QString flagName(CullFlag flag)
{
    return flag == CullFlag::Pick ? u"pick"_s : flag == CullFlag::Reject ? u"reject"_s : u"none"_s;
}

} // namespace

CullActions::CullActions(QObject *parent) : QObject(parent) {}

void CullActions::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_service)
        disconnect(m_service, nullptr, this, nullptr);
    m_session = session;
    m_service = core::CullService::of(session);
    if (m_service) {
        connect(m_service, &core::CullService::marksChanged, this, &CullActions::marksChanged);
        connect(m_service, &core::CullService::undoChanged, this, &CullActions::undoChanged);
        connect(m_service, &core::CullService::feedback, this, &CullActions::feedback);
    }
    Q_EMIT sessionChanged();
    Q_EMIT marksChanged();
    Q_EMIT undoChanged();
}

bool CullActions::autoAdvance() const
{
    return QSettings().value(u"culling/autoAdvance"_s, true).toBool();
}

void CullActions::setAutoAdvance(bool value)
{
    if (value == autoAdvance())
        return;
    QSettings().setValue(u"culling/autoAdvance"_s, value);
    Q_EMIT autoAdvanceChanged();
}

QString CullActions::undoText() const
{
    return m_service ? m_service->undoText() : tr("Undo Rating");
}

QString CullActions::markText(const CullMark &mark)
{
    QStringList parts;
    if (mark.flag == CullFlag::Pick)
        parts << tr("Pick");
    else if (mark.flag == CullFlag::Reject)
        parts << tr("Rejected");
    if (mark.rating > 0)
        parts << domain::CullTags::ratingName(mark.rating);
    return parts.join(u"  "_s);
}

QVariantMap CullActions::mark(qint64 fileId) const
{
    const CullMark m = m_service ? m_service->mark(fileId) : CullMark();
    return {{u"rating"_s, m.rating},
            {u"flag"_s, flagName(m.flag)},
            {u"stars"_s, m.rating > 0 ? domain::CullTags::ratingName(m.rating) : QString()},
            {u"text"_s, markText(m)},
            {u"empty"_s, m.isEmpty()}};
}

bool CullActions::isCullingKey(const QString &text, int modifiers)
{
    if (text.size() != 1)
        return false;
    // Bare keys only (Shift is how some layouts type digits); never with Ctrl/⌘, Alt or Meta.
    if (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    return domain::CullCommand::fromKey(text.at(0)).has_value();
}

bool CullActions::key(const QVariantList &fileIds, const QString &text)
{
    if (!m_service || text.size() != 1)
        return false;
    const auto command = domain::CullCommand::fromKey(text.at(0));
    const auto ids = toIds(fileIds);
    if (!command || ids.isEmpty())
        return false;
    m_service->apply(ids, *command);
    return true;
}

void CullActions::rate(const QVariantList &fileIds, int stars)
{
    if (m_service)
        m_service->apply(toIds(fileIds), domain::CullCommand::rate(stars));
}

void CullActions::flag(const QVariantList &fileIds, const QString &flag)
{
    if (!m_service)
        return;
    const CullFlag f = flag == u"pick" ? CullFlag::Pick : flag == u"reject" ? CullFlag::Reject : CullFlag::None;
    m_service->apply(toIds(fileIds), domain::CullCommand::ofFlag(f));
}

void CullActions::setMarks(const QVariantList &marks)
{
    if (!m_service)
        return;
    QHash<FileId, CullMark> targets;
    for (const auto &value : marks) {
        const auto map = value.toMap();
        const QString flag = map.value(u"flag"_s).toString();
        targets.insert(map.value(u"fileId"_s).toLongLong(),
                       CullMark(map.value(u"rating"_s).toInt(), flag == u"pick"     ? CullFlag::Pick
                                                                : flag == u"reject" ? CullFlag::Reject
                                                                                    : CullFlag::None));
    }
    m_service->setMarks(targets);
}

void CullActions::undo()
{
    if (m_service)
        m_service->undo();
}

QVariantList CullActions::rejectedFiles()
{
    return m_service ? idList(m_service->rejectedFiles()) : QVariantList();
}

QString CullActions::importKey(const QString &deviceId, const QString &relativePath, const QString &text)
{
    if (!m_service || text.size() != 1)
        return {};
    const auto command = domain::CullCommand::fromKey(text.at(0));
    if (!command)
        return importMarkText(deviceId, relativePath);
    const CullMark mark = command->applied(m_service->importMark(deviceId, relativePath));
    m_service->setImportMark(deviceId, relativePath, mark);
    return markText(mark);
}

QString CullActions::importMarkText(const QString &deviceId, const QString &relativePath) const
{
    return m_service ? markText(m_service->importMark(deviceId, relativePath)) : QString();
}

void CullActions::applyPendingMarks()
{
    if (m_service)
        m_service->applyPendingMarks();
}

} // namespace ncp::ui
