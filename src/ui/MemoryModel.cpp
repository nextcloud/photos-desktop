// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MemoryModel.h"

#include "domain/CacheImportance.h"     // d8-quality
#include "store/CacheImportanceStore.h" // d8-quality
#include "store/IndexQueries.h"
#include "store/Readers.h"
#include "store/SearchStore.h"
#include "store/Sqlite.h"

#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

Q_DECLARE_LOGGING_CATEGORY(lcSearchUi) // defined in VocabularyLoader.cpp

using namespace Qt::StringLiterals;
using ncp::domain::SearchFilter;

namespace ncp::ui {

namespace {

QString joinedIds(const QList<qint64> &ids)
{
    QStringList parts;
    parts.reserve(ids.size());
    for (const auto id : ids)
        parts.append(QString::number(id));
    return parts.join(u',');
}

} // namespace

MemoryModel::MemoryModel(QObject *parent) : QAbstractListModel(parent)
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &MemoryModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && tables.contains(u"media"_s))
                    m_debounce.start(m_rows.empty() ? 500 : 4000);
            });
    // On this day changes at midnight.
    m_dayTimer.setInterval(10 * 60 * 1000);
    connect(&m_dayTimer, &QTimer::timeout, this, [this] {
        if (QDate::currentDate() != m_day)
            reload();
    });
    m_dayTimer.start();
}

void MemoryModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void MemoryModel::setLimit(int limit)
{
    if (m_limit == limit)
        return;
    beginResetModel();
    m_limit = limit;
    endResetModel();
    Q_EMIT limitChanged();
    Q_EMIT countChanged();
}

void MemoryModel::reload()
{
    if (!m_session) {
        beginResetModel();
        m_rows.clear();
        endResetModel();
        Q_EMIT countChanged();
        return;
    }
    m_day = QDate::currentDate();
    const QString path = m_session->databasePath();
    const auto generation = ++m_generation;
    QtConcurrent::run([path] {
        std::vector<Row> rows;
        try {
            auto &db = store::threadReader(path).db();
            const auto items = store::Discover::memoryItems(db);
            const domain::CalendarContext calendar;
            std::vector<domain::Memory> memories =
                domain::Memories::onThisDay(items, QDateTime::currentDateTime(), calendar);
            if (auto recap = domain::Memories::yearRecap(items, std::nullopt, calendar))
                memories.push_back(std::move(*recap));
            for (auto &trip : domain::Memories::trips(items, calendar))
                memories.push_back(std::move(trip));
            QList<qint64> covers;
            for (const auto &memory : memories)
                covers.append(memory.cover);
            const QHash<qint64, QString> etags = store::IndexQueries::etags(db, covers);
            for (auto &memory : memories) {
                Row row;
                row.subtitle = domain::Memories::dateLine(memory, calendar).value_or(QString());
                row.coverEtag = etags.value(memory.cover);
                row.memory = std::move(memory);
                rows.push_back(std::move(row));
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcSearchUi) << "memories:" << error.message();
        }
        return rows;
    }).then(this, [this, generation](std::vector<Row> rows) {
        if (generation != m_generation)
            return;
        // d8-quality: memory covers rank high in the preview cache (Apple §18.2.2); rewritten only when they changed.
        if (m_session) {
            QList<FileId> covers;
            for (const Row &row : rows)
                covers.append(row.memory.cover);
            try {
                store::CacheImportanceStore(m_session->store().db())
                    .setRole(domain::CacheImportance::MemoryCover, covers);
            } catch (const store::SqlError &) {
            }
        }
        beginResetModel();
        m_rows = std::move(rows);
        m_loaded = true;
        endResetModel();
        Q_EMIT countChanged();
    });
}

int MemoryModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    const int count = int(m_rows.size());
    return m_limit > 0 ? std::min(count, m_limit) : count;
}

QVariant MemoryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount())
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case MemoryIdRole:
        return row.memory.id;
    case Qt::DisplayRole:
    case TitleRole:
        return row.memory.title;
    case SubtitleRole:
        return row.subtitle;
    case KindRole:
        return row.memory.kindName();
    case CoverRole:
        return row.memory.cover;
    case CoverEtagRole:
        return row.coverEtag;
    case ItemCountRole:
        return int(row.memory.items.size());
    case FileIdsRole:
        return joinedIds(row.memory.items);
    }
    return {};
}

QHash<int, QByteArray> MemoryModel::roleNames() const
{
    return {{MemoryIdRole, "memoryId"},   {TitleRole, "title"},    {SubtitleRole, "subtitle"},
            {KindRole, "kind"},           {CoverRole, "cover"},    {CoverEtagRole, "coverEtag"},
            {ItemCountRole, "itemCount"}, {FileIdsRole, "fileIds"}};
}

QVariantMap MemoryModel::toMap(const Row &row) const
{
    return {{u"memoryId"_s, row.memory.id},
            {u"title"_s, row.memory.title},
            {u"subtitle"_s, row.subtitle},
            {u"kind"_s, row.memory.kindName()},
            {u"cover"_s, row.memory.cover},
            {u"coverEtag"_s, row.coverEtag},
            {u"itemCount"_s, int(row.memory.items.size())},
            {u"fileIds"_s, joinedIds(row.memory.items)}};
}

QVariantMap MemoryModel::get(int row) const
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    return toMap(m_rows[size_t(row)]);
}

QVariantMap MemoryModel::memory(const QString &memoryId) const
{
    for (const auto &row : m_rows) {
        if (row.memory.id == memoryId)
            return toMap(row);
    }
    return {};
}

int MemoryModel::countOf(const QString &kind) const
{
    return int(
        std::count_if(m_rows.begin(), m_rows.end(), [&](const Row &row) { return row.memory.kindName() == kind; }));
}

QString MemoryModel::albumName(const QString &memoryId) const
{
    QSet<QString> existing;
    if (m_session) {
        for (const auto &album : m_session->store().albums(AlbumKind::Own))
            existing.insert(album.title);
    }
    for (const auto &row : m_rows) {
        if (row.memory.id == memoryId)
            return domain::Memories::albumName(row.memory, existing);
    }
    return {};
}

} // namespace ncp::ui
