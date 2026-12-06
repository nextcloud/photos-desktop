// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TagModel.h"

#include "core/Policy.h"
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

TagModel::TagModel(QObject *parent) : QAbstractListModel(parent)
{
    observe(this, m_debounce, {u"tag", u"tagItem"});
    connect(&m_debounce, &QTimer::timeout, this, &TagModel::reload);
}

void TagModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    m_debounce.start(0);
}

void TagModel::setInUseOnly(bool value)
{
    if (m_inUseOnly == value)
        return;
    m_inUseOnly = value;
    Q_EMIT inUseOnlyChanged();
    m_debounce.start(0);
}

void TagModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            for (auto &tag : store::DiscoverStore(m_session->store()).tags(m_inUseOnly)) {
                if (!m_inUseOnly && (!tag.isUserVisible || !tag.isUserAssignable))
                    continue;
                const QString etag = etagOf(m_session->store(), tag.coverFileId);
                m_rows.push_back({std::move(tag), etag});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcDiscoverUi) << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int TagModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant TagModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case TagIdRole:
        return row.tag.id;
    case NameRole:
        return row.tag.name;
    case ItemCountRole:
        return row.tag.itemCount;
    case CoverRole:
        return qint64(row.tag.coverFileId.value_or(0));
    case CoverEtagRole:
        return row.coverEtag;
    case ColorRole:
        return row.tag.color.isEmpty() || row.tag.color.startsWith(u'#') ? row.tag.color : u'#' + row.tag.color;
    case CanAssignRole:
        return row.tag.canAssign;
    default:
        return {};
    }
}

QHash<int, QByteArray> TagModel::roleNames() const
{
    return {{TagIdRole, "tagId"},         {NameRole, "name"},      {ItemCountRole, "itemCount"}, {CoverRole, "cover"},
            {CoverEtagRole, "coverEtag"}, {ColorRole, "tagColor"}, {CanAssignRole, "canAssign"}};
}

QVariantMap TagModel::get(int row) const
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    const auto &r = m_rows[size_t(row)];
    return {{u"tagId"_s, r.tag.id}, {u"name"_s, r.tag.name}, {u"itemCount"_s, r.tag.itemCount}};
}

int TagModel::indexOfName(const QString &name) const
{
    const QString clean = name.trimmed();
    for (int i = 0; i < int(m_rows.size()); ++i) {
        if (m_rows[size_t(i)].tag.name.compare(clean, Qt::CaseInsensitive) == 0)
            return i;
    }
    return -1;
}

} // namespace ncp::ui
