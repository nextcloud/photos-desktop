// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Edit in…" (Apple §15.2).

#pragma once

#include "core/CullEditors.h"
#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

/// "Edit in…" (Apple §15.2).
class CullEditorsModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QVariantList editors READ editors NOTIFY sessionChanged)
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY sessionsChanged)
    Q_PROPERTY(bool saveAsCopy READ saveAsCopy WRITE setSaveAsCopy NOTIFY saveAsCopyChanged)

public:
    explicit CullEditorsModel(QObject *parent = nullptr);
    QVariantList editors() const { return m_editors ? m_editors->editors() : QVariantList(); }
    QVariantList sessions() const { return m_editors ? m_editors->sessions() : QVariantList(); }
    bool saveAsCopy() const { return m_editors && m_editors->saveAsCopy(); }
    void setSaveAsCopy(bool copy);
    Q_INVOKABLE void edit(qint64 fileId, const QString &editorId);
    Q_INVOKABLE void done(qint64 fileId);
    Q_INVOKABLE QString localPath(qint64 fileId) const;

Q_SIGNALS:
    void sessionChanged();
    void sessionsChanged();
    void saveAsCopyChanged();
    void message(const QString &text);

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QPointer<core::CullEditors> m_editors;
};

} // namespace ncp::ui
