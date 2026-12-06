// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Places of the session's account (server places).

#pragma once

#include "core/Session.h"
#include "SessionBound.h"
#include "store/AccountStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

/// Places of the session's account (server places).
class PlaceModel : public QAbstractListModel, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { NameRole = Qt::UserRole + 1, CountryRole, ItemCountRole, CoverRole, CoverEtagRole };
    explicit PlaceModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void sessionChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        Place place;
        QString coverEtag;
    };
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

} // namespace ncp::ui
