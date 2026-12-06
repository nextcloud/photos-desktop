// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LabelActions.h"

#include "net/LabelsApi.h"
#include "store/Sqlite.h"

using namespace Qt::StringLiterals;

namespace ncp::ui {

LabelActions::LabelActions(QObject *parent) : QObject(parent) {}

void LabelActions::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_discover)
        disconnect(m_discover, nullptr, this, nullptr);
    m_session = session;
    m_discover = core::Discover::of(session);
    if (m_discover) {
        connect(m_discover, &core::Discover::stateChanged, this, &LabelActions::stateChanged);
        connect(m_discover, &core::Discover::personRenamed, this, &LabelActions::personRenamed);
        connect(m_discover, &core::Discover::tagCreated, this, &LabelActions::tagCreated);
    }
    Q_EMIT sessionChanged();
    Q_EMIT stateChanged();
}

void LabelActions::refreshLabels(bool force)
{
    if (m_discover)
        m_discover->refreshLabels(force);
}

void LabelActions::refreshTag(qint64 tagId)
{
    if (m_discover)
        m_discover->refreshTag(tagId);
}

void LabelActions::refreshPerson(const QString &name)
{
    if (m_discover)
        m_discover->refreshPerson(name);
}

void LabelActions::renamePerson(const QString &name, const QString &newName)
{
    if (m_discover)
        m_discover->renamePerson(name, newName);
}

void LabelActions::loadAssignableTags()
{
    if (m_discover)
        m_discover->loadAssignableTags();
}

void LabelActions::changeTags(const QVariantList &fileIds, const QVariantList &addTagIds,
                              const QVariantList &removeTagIds)
{
    if (m_discover)
        m_discover->changeTags(fileIds, addTagIds, removeTagIds);
}

void LabelActions::createTag(const QString &name, const QVariantList &fileIds)
{
    if (m_discover)
        m_discover->createTag(name, fileIds);
}

QVariantMap LabelActions::tagUsage(const QVariantList &fileIds)
{
    return m_discover ? m_discover->tagUsage(fileIds) : QVariantMap();
}

} // namespace ncp::ui
