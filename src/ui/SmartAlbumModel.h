// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Smart albums kept on this device.

#pragma once

#include "core/Session.h"
#include "store/SearchStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

/// Smart albums kept on this device.
class SmartAlbumModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { SmartAlbumIdRole = Qt::UserRole + 1, NameRole, SummaryRole, FiltersJsonRole };
    explicit SmartAlbumModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QVariantMap get(const QString &id) const;
    Q_INVOKABLE void rename(const QString &id, const QString &name);
    Q_INVOKABLE void remove(const QString &id);

Q_SIGNALS:
    void sessionChanged();
    void countChanged();

private:
    void reload();
    QPointer<core::Session> m_session;
    std::vector<store::Discover::SmartAlbum> m_rows;
    QTimer m_debounce;
};

} // namespace ncp::ui
