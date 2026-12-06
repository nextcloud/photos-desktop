// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Albums (own, shared, or all) of the session's account.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"
#include "store/AccountStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

/// Albums (own, shared, or all) of the session's account.
class AlbumModel : public QAbstractListModel, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY kindChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY kindChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        ItemCountRole,
        CoverRole,
        CoverEtagRole,
        IsSharedRole,
        OwnerRole,
        LocationRole,
        DateTextRole
    };
    explicit AlbumModel(QObject *parent = nullptr);
    QString kind() const { return m_kind; }
    void setKind(const QString &kind);
    int limit() const { return m_limit; }
    void setLimit(int limit);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE QVariantMap get(int row) const;

Q_SIGNALS:
    void sessionChanged();
    void kindChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        Album album;
        QString coverEtag;
    };
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_kind = QStringLiteral("all");
    int m_limit = 0;
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

} // namespace ncp::ui
