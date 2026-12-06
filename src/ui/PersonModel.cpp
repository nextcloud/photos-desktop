// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PersonModel.h"

#include "DiscoverModelsShared.h"
#include "net/Client.h"
#include "net/Http.h"
#include "net/LabelsApi.h"
#include "store/Sqlite.h"

#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(lcDiscoverUi) // defined in MapClusterModel.cpp

using namespace Qt::StringLiterals;

namespace ncp::ui {

using namespace DiscoverModelsShared;

PersonModel::PersonModel(QObject *parent) : QAbstractListModel(parent)
{
    observe(this, m_debounce, {u"person"});
    connect(&m_debounce, &QTimer::timeout, this, &PersonModel::reload);
}

void PersonModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    m_debounce.start(0);
}

void PersonModel::setFilter(const QString &filter)
{
    if (m_filter == filter)
        return;
    m_filter = filter;
    Q_EMIT filterChanged();
    m_debounce.start(0);
}

void PersonModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            for (auto &person : store::DiscoverStore(m_session->store()).people()) {
                if ((m_filter == u"named" && !person.isNamed()) || (m_filter == u"unnamed" && person.isNamed()))
                    continue;
                const QString etag = etagOf(m_session->store(), person.coverFileId);
                m_rows.push_back({std::move(person), etag});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcDiscoverUi) << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int PersonModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant PersonModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case NameRole:
        return row.person.name;
    case ItemCountRole:
        return row.person.itemCount;
    case CoverRole:
        return qint64(row.person.coverFileId.value_or(0));
    case CoverEtagRole:
        return row.coverEtag;
    case BoxRole:
        return row.person.coverBox ? QVariant(*row.person.coverBox) : QVariant(QRectF());
    case IsNamedRole:
        return row.person.isNamed();
    default:
        return {};
    }
}

QHash<int, QByteArray> PersonModel::roleNames() const
{
    return {{NameRole, "name"},           {ItemCountRole, "itemCount"}, {CoverRole, "cover"},
            {CoverEtagRole, "coverEtag"}, {BoxRole, "faceBox"},         {IsNamedRole, "isNamed"}};
}

} // namespace ncp::ui
