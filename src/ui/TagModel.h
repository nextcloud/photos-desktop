// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// System tags of the account: those in use (Tags page) or all assignable ones (the tag picker).

#pragma once

#include "core/Discover.h"
#include "core/Session.h"
#include "SessionBound.h"
#include "store/DiscoverStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

/// System tags of the account: those in use (Tags page) or all assignable ones (the tag picker).
class TagModel : public QAbstractListModel, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool inUseOnly READ inUseOnly WRITE setInUseOnly NOTIFY inUseOnlyChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        TagIdRole = Qt::UserRole + 1,
        NameRole,
        ItemCountRole,
        CoverRole,
        CoverEtagRole,
        ColorRole,
        CanAssignRole
    };
    explicit TagModel(QObject *parent = nullptr);
    bool inUseOnly() const { return m_inUseOnly; }
    void setInUseOnly(bool value);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE QVariantMap get(int row) const;
    /// The row of the tag with this name (case-insensitive), or -1.
    Q_INVOKABLE int indexOfName(const QString &name) const;

Q_SIGNALS:
    void sessionChanged();
    void inUseOnlyChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        store::TagRow tag;
        QString coverEtag;
    };
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    bool m_inUseOnly = true;
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

} // namespace ncp::ui
