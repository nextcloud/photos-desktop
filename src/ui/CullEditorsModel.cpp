// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CullEditorsModel.h"

using namespace Qt::StringLiterals;

namespace ncp::ui {

CullEditorsModel::CullEditorsModel(QObject *parent) : QObject(parent) {}

void CullEditorsModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_editors)
        disconnect(m_editors, nullptr, this, nullptr);
    m_session = session;
    m_editors = core::CullEditors::of(session);
    if (m_editors) {
        connect(m_editors, &core::CullEditors::sessionsChanged, this, &CullEditorsModel::sessionsChanged);
        connect(m_editors, &core::CullEditors::message, this, &CullEditorsModel::message);
    }
    Q_EMIT sessionChanged();
    Q_EMIT sessionsChanged();
    Q_EMIT saveAsCopyChanged();
}

void CullEditorsModel::setSaveAsCopy(bool copy)
{
    if (!m_editors || copy == saveAsCopy())
        return;
    m_editors->setSaveAsCopy(copy);
    Q_EMIT saveAsCopyChanged();
}

void CullEditorsModel::edit(qint64 fileId, const QString &editorId)
{
    if (m_editors)
        m_editors->edit(fileId, editorId);
}

void CullEditorsModel::done(qint64 fileId)
{
    if (m_editors)
        m_editors->done(fileId);
}

QString CullEditorsModel::localPath(qint64 fileId) const
{
    return m_editors ? m_editors->localPath(fileId) : QString();
}

} // namespace ncp::ui
