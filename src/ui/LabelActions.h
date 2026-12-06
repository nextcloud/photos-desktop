// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Discover actions for QML (people, tags), on the session's `core::Discover`.

#pragma once

#include "core/Discover.h"
#include "core/Session.h"
#include "SessionBound.h"
#include "store/DiscoverStore.h"

#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

/// The Discover actions for QML (people, tags), on the session's `core::Discover`.
class LabelActions : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// `core::Discover::PeopleState`: 0 unknown, 1 ready, 2 the server does not let apps read people, 3 failed.
    Q_PROPERTY(int peopleState READ peopleState NOTIFY stateChanged)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY stateChanged)

public:
    explicit LabelActions(QObject *parent = nullptr);
    int peopleState() const { return m_discover ? m_discover->peopleState() : 0; }
    bool refreshing() const { return m_discover && m_discover->refreshing(); }

    Q_INVOKABLE void refreshLabels(bool force = false);
    Q_INVOKABLE void refreshTag(qint64 tagId);
    Q_INVOKABLE void refreshPerson(const QString &name);
    Q_INVOKABLE void renamePerson(const QString &name, const QString &newName);
    Q_INVOKABLE void loadAssignableTags();
    Q_INVOKABLE void changeTags(const QVariantList &fileIds, const QVariantList &addTagIds,
                                const QVariantList &removeTagIds);
    Q_INVOKABLE void createTag(const QString &name, const QVariantList &fileIds);
    Q_INVOKABLE QVariantMap tagUsage(const QVariantList &fileIds);

Q_SIGNALS:
    void sessionChanged();
    void stateChanged();
    void personRenamed(const QString &name, const QString &newName);
    void tagCreated(qint64 tagId, const QString &name);

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QPointer<core::Discover> m_discover;
};

} // namespace ncp::ui
