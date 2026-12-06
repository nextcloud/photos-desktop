// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AlbumModel.h"

#include "core/CaptureLocalLayer.h"
#include "domain/Timeline.h"
#include "store/Sqlite.h"

#include <QDateTime>
#include <QLocale>
#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(lcModels) // defined in MediaModel.cpp

using namespace Qt::StringLiterals;

namespace ncp::ui {

AlbumModel::AlbumModel(QObject *parent) : QAbstractListModel(parent)
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &AlbumModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() &&
                    (tables.contains(u"album"_s) || tables.contains(u"media"_s)))
                    m_debounce.start(200);
            });
}

void AlbumModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    m_debounce.start(0);
}

void AlbumModel::setKind(const QString &kind)
{
    if (m_kind == kind)
        return;
    m_kind = kind;
    Q_EMIT kindChanged();
    m_debounce.start(0);
}

void AlbumModel::setLimit(int limit)
{
    if (m_limit == limit)
        return;
    m_limit = limit;
    Q_EMIT kindChanged();
    m_debounce.start(0);
}

void AlbumModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            std::optional<AlbumKind> kind;
            if (m_kind == u"own")
                kind = AlbumKind::Own;
            else if (m_kind == u"shared")
                kind = AlbumKind::Shared;
            for (auto &album : m_session->store().albums(kind)) {
                if (m_limit > 0 && int(m_rows.size()) >= m_limit)
                    break;
                QString etag;
                if (const auto cover = album.displayCover()) {
                    if (const auto item = m_session->store().anyItem(*cover))
                        etag = item->etag;
                }
                m_rows.push_back({std::move(album), etag});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcModels) << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int AlbumModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

static QString dateRangeText(const std::optional<double> &start, const std::optional<double> &end)
{
    if (!start && !end)
        return {};
    const QLocale locale;
    const auto a = QDateTime::fromSecsSinceEpoch(qint64(start.value_or(*end))).date();
    const auto b = QDateTime::fromSecsSinceEpoch(qint64(end.value_or(*start))).date();
    if (a.year() == b.year() && a.month() == b.month())
        return locale.toString(a, u"MMMM yyyy"_s);
    if (a.year() == b.year())
        return locale.toString(a, u"MMM"_s) + u" – "_s + locale.toString(b, u"MMM yyyy"_s);
    return locale.toString(a, u"MMM yyyy"_s) + u" – "_s + locale.toString(b, u"MMM yyyy"_s);
}

QVariant AlbumModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case IdRole:
        return row.album.id();
    case TitleRole:
        return row.album.title;
    case ItemCountRole:
        return row.album.itemCount;
    case CoverRole:
        return qint64(row.album.displayCover().value_or(0));
    case CoverEtagRole:
        return row.coverEtag;
    case IsSharedRole:
        return row.album.kind == AlbumKind::Shared;
    case OwnerRole:
        return row.album.ownerDisplayName.isEmpty() ? row.album.ownerId : row.album.ownerDisplayName;
    case LocationRole:
        return row.album.location;
    case DateTextRole:
        return dateRangeText(row.album.dateStart, row.album.dateEnd);
    default:
        return {};
    }
}

QHash<int, QByteArray> AlbumModel::roleNames() const
{
    return {{IdRole, "albumId"},  {TitleRole, "title"},         {ItemCountRole, "itemCount"},
            {CoverRole, "cover"}, {CoverEtagRole, "coverEtag"}, {IsSharedRole, "isShared"},
            {OwnerRole, "owner"}, {LocationRole, "location"},   {DateTextRole, "dateText"}};
}

QVariantMap AlbumModel::get(int row) const
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    const auto &r = m_rows[size_t(row)];
    return {
        {u"albumId"_s, r.album.id()}, {u"title"_s, r.album.title}, {u"isShared"_s, r.album.kind == AlbumKind::Shared}};
}

} // namespace ncp::ui
