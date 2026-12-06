// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SmartAlbumModel.h"

#include "domain/SmartRule.h" // organize
#include "SearchModelsShared.h"
#include "store/Sqlite.h"

#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(lcSearchUi) // defined in VocabularyLoader.cpp

using namespace Qt::StringLiterals;
using ncp::domain::SearchFilter;

namespace ncp::ui {

using namespace SearchModelsShared;

SmartAlbumModel::SmartAlbumModel(QObject *parent) : QAbstractListModel(parent)
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &SmartAlbumModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && tables.contains(u"smartAlbum"_s))
                    m_debounce.start(50);
            });
}

void SmartAlbumModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void SmartAlbumModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            m_rows = store::Discover::smartAlbums(m_session->store().db());
        } catch (const store::SqlError &error) {
            qCWarning(lcSearchUi) << "smart albums:" << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int SmartAlbumModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant SmartAlbumModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case SmartAlbumIdRole:
        return row.id;
    case Qt::DisplayRole:
    case NameRole:
        return row.name;
    case SummaryRole: {
        // organize: an album made with the rule builder shows its rule.
        if (!row.rules.isEmpty())
            return domain::SmartRule::fromJsonString(row.rules).summary();
        QStringList labels;
        for (const auto &filter : row.filters)
            labels.append(filter.label());
        return labels.join(u" · "_s);
    }
    case FiltersJsonRole:
        return !row.rules.isEmpty() ? row.rules : filtersJson(row.filters); // organize: rule albums
    }
    return {};
}

QHash<int, QByteArray> SmartAlbumModel::roleNames() const
{
    return {{SmartAlbumIdRole, "smartAlbumId"},
            {NameRole, "name"},
            {SummaryRole, "summary"},
            {FiltersJsonRole, "filtersJson"}};
}

QVariantMap SmartAlbumModel::get(const QString &id) const
{
    for (int i = 0; i < int(m_rows.size()); ++i) {
        if (m_rows[size_t(i)].id == id) {
            const auto idx = index(i);
            return {{u"smartAlbumId"_s, id},
                    {u"name"_s, data(idx, NameRole)},
                    {u"summary"_s, data(idx, SummaryRole)},
                    {u"filtersJson"_s, data(idx, FiltersJsonRole)}};
        }
    }
    return {};
}

void SmartAlbumModel::rename(const QString &id, const QString &name)
{
    if (m_session && !name.trimmed().isEmpty())
        store::Discover::renameSmartAlbum(m_session->store().db(), id, name.trimmed());
}

void SmartAlbumModel::remove(const QString &id)
{
    if (m_session)
        store::Discover::removeSmartAlbum(m_session->store().db(), id);
}

} // namespace ncp::ui
