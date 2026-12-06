// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PlaceModel.h"

#include "core/CaptureLocalLayer.h"
#include "domain/Timeline.h"
#include "store/Sqlite.h"

#include <QLocale>
#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(lcModels) // defined in MediaModel.cpp

using namespace Qt::StringLiterals;

namespace ncp::ui {

PlaceModel::PlaceModel(QObject *parent) : QAbstractListModel(parent)
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &PlaceModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && tables.contains(u"place"_s))
                    m_debounce.start(200);
            });
}

void PlaceModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    m_debounce.start(0);
}

void PlaceModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            for (auto &place : m_session->store().places()) {
                QString etag;
                if (place.coverFileId) {
                    if (const auto item = m_session->store().anyItem(*place.coverFileId))
                        etag = item->etag;
                }
                m_rows.push_back({std::move(place), etag});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcModels) << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int PlaceModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant PlaceModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case NameRole:
        return row.place.name;
    case CountryRole:
        return row.place.countryCode.isEmpty()
                   ? QString()
                   : QLocale::territoryToString(QLocale::codeToTerritory(row.place.countryCode.toUpper()));
    case ItemCountRole:
        return row.place.itemCount;
    case CoverRole:
        return qint64(row.place.coverFileId.value_or(0));
    case CoverEtagRole:
        return row.coverEtag;
    default:
        return {};
    }
}

QHash<int, QByteArray> PlaceModel::roleNames() const
{
    return {{NameRole, "name"},
            {CountryRole, "country"},
            {ItemCountRole, "itemCount"},
            {CoverRole, "cover"},
            {CoverEtagRole, "coverEtag"}};
}

} // namespace ncp::ui
