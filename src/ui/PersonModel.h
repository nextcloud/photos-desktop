// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// People (Recognize face clusters): named ones, unnamed ones, or all.

#pragma once

#include "core/Discover.h"
#include "core/Session.h"
#include "domain/MapClusters.h"
#include "SessionBound.h"
#include "store/DiscoverStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

/// People (Recognize face clusters): named ones, unnamed ones, or all.
class PersonModel : public QAbstractListModel, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// "named", "unnamed" or "all".
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { NameRole = Qt::UserRole + 1, ItemCountRole, CoverRole, CoverEtagRole, BoxRole, IsNamedRole };
    explicit PersonModel(QObject *parent = nullptr);
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void sessionChanged();
    void filterChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        store::PersonRow person;
        QString coverEtag;
    };
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_filter = QStringLiteral("all");
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

} // namespace ncp::ui
