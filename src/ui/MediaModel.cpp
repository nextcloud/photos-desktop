// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MediaModel.h"

#include "core/CaptureLocalLayer.h"
#include "domain/Timeline.h"
#include "PreviewUrl.h"
#include "store/Readers.h"
#include "store/Sqlite.h"

#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcModels, "ncp.ui.models")

using namespace Qt::StringLiterals;

namespace ncp::ui {

MediaModel::MediaModel(QObject *parent) : QAbstractListModel(parent), m_items(std::make_shared<Items>())
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &MediaModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (!m_session || path != m_session->databasePath())
                    return;
                if (tables.intersects(store::AccountStore::tablesFor(filter())))
                    schedule(m_items->empty() ? 50 : 300);
            });
    // capture: photos not backed up yet join the Library's timeline (SPEC §7.17.5).
    if (auto *layer = core::CaptureLocalLayer::instance()) {
        connect(layer, &core::CaptureLocalLayer::changed, this, [this] {
            if (core::CaptureLocalLayer::appliesTo(filter()))
                schedule(100);
        });
    }
}

void MediaModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    schedule();
}

void MediaModel::setSource(const QString &source)
{
    if (m_source == source)
        return;
    m_source = source;
    Q_EMIT filterChanged();
    schedule();
}

void MediaModel::setKey(const QString &key)
{
    if (m_key == key)
        return;
    m_key = key;
    Q_EMIT filterChanged();
    schedule();
}

void MediaModel::setKind(const QString &kind)
{
    if (m_kind == kind)
        return;
    m_kind = kind;
    Q_EMIT filterChanged();
    schedule();
}

void MediaModel::setFavoritesOnly(bool value)
{
    if (m_favoritesOnly == value)
        return;
    m_favoritesOnly = value;
    Q_EMIT filterChanged();
    schedule();
}

// photographer: ratings and flags, and ids in the key's order.
void MediaModel::setCullFilter(const QString &filter)
{
    if (m_cullFilter == filter)
        return;
    m_cullFilter = filter;
    Q_EMIT filterChanged();
    schedule();
}

void MediaModel::setKeepOrder(bool value)
{
    if (m_keepOrder == value)
        return;
    m_keepOrder = value;
    Q_EMIT filterChanged();
    schedule();
}

store::MediaFilter MediaModel::filter() const
{
    using S = store::MediaFilter::Source;
    store::MediaFilter filter;
    static const QHash<QString, S> sources{
        {u"timeline"_s, S::Timeline},
        {u"album"_s, S::Album},
        {u"place"_s, S::Place},
        {u"person"_s, S::Person},
        {u"tag"_s, S::Tag},
        {u"folder"_s, S::Folder},
        {u"archive"_s, S::Archive},
        {u"search"_s, S::Search},
        // Map (discover); search chips (JSON) and memories (comma-separated file ids)
        {u"region"_s, S::Region},
        {u"query"_s, S::Query},
        {u"ids"_s, S::Ids},
        {u"recent"_s, S::Recent}};
    filter.source = sources.value(m_source, S::Timeline);
    filter.key = m_key;
    filter.cull = m_cullFilter; // photographer
    if (filter.source == S::Ids) {
        for (const auto &part : QStringView(m_key).split(u','))
            filter.ids.append(part.toLongLong());
    }
    filter.kind = m_kind == u"photos"   ? store::MediaFilter::Kind::Photos
                  : m_kind == u"videos" ? store::MediaFilter::Kind::Videos
                                        : store::MediaFilter::Kind::All;
    filter.favoritesOnly = m_favoritesOnly;
    return filter;
}

void MediaModel::schedule(int delayMs)
{
    m_debounce.start(delayMs);
}

void MediaModel::reload()
{
    if (!m_session) {
        beginResetModel();
        m_items = std::make_shared<Items>();
        m_indexByFile.clear();
        endResetModel();
        Q_EMIT countChanged();
        Q_EMIT itemsReplaced();
        return;
    }
    if (m_queryRunning) {
        m_queryAgain = true;
        return;
    }
    if ((filter().source == store::MediaFilter::Source::Search ||
         filter().source == store::MediaFilter::Source::Query || filter().source == store::MediaFilter::Source::Ids) &&
        (m_key.trimmed().isEmpty() || m_key.trimmed() == u"[]")) {
        beginResetModel();
        m_items = std::make_shared<Items>();
        m_indexByFile.clear();
        endResetModel();
        m_loaded = true;
        Q_EMIT countChanged();
        Q_EMIT itemsReplaced();
        return;
    }
    m_queryRunning = true;
    const auto generation = ++m_generation;
    const QString path = m_session->databasePath();
    const auto filter = this->filter();
    const bool keepOrder = m_keepOrder && filter.source == store::MediaFilter::Source::Ids; // photographer
    auto future = QtConcurrent::run([path, filter, keepOrder]() -> std::shared_ptr<const Items> {
        try {
            auto items = store::threadReader(path).gridItems(filter);
            if (keepOrder) {
                QHash<FileId, int> position;
                for (int i = 0; i < int(filter.ids.size()); ++i)
                    position.insert(filter.ids[i], i);
                std::stable_sort(items.begin(), items.end(), [&](const store::GridItem &a, const store::GridItem &b) {
                    return position.value(a.fileId) < position.value(b.fileId);
                });
            }
            // capture: merged in one pass by time (SPEC §7.17.5).
            if (const auto local = core::CaptureLocalLayer::snapshot(path);
                local && core::CaptureLocalLayer::appliesTo(filter))
                return std::make_shared<const Items>(core::CaptureLocalLayer::merge(items, *local, filter));
            return std::make_shared<const Items>(std::move(items));
        } catch (const store::SqlError &error) {
            qCWarning(lcModels) << "query failed:" << error.message();
            return nullptr;
        }
    });
    future.then(this, [this, generation](std::shared_ptr<const Items> items) {
        m_queryRunning = false;
        if (m_queryAgain) {
            m_queryAgain = false;
            schedule();
        }
        if (generation != m_generation || !items)
            return;
        // Replace rows; QML views of this model are small (filmstrip, counts), the grid reads `items()`.
        beginResetModel();
        m_items = std::move(items);
        m_indexByFile.clear();
        m_indexByFile.reserve(qsizetype(m_items->size()));
        for (int i = 0; i < int(m_items->size()); ++i)
            m_indexByFile.insert((*m_items)[size_t(i)].fileId, i);
        endResetModel();
        m_loaded = true;
        Q_EMIT countChanged();
        Q_EMIT itemsReplaced();
    });
}

int MediaModel::photoCount() const
{
    int count = 0;
    for (const auto &item : *m_items)
        count += item.isVideo || item.backup != store::GridItem::Backup::None ? 0 : 1; // capture: server items only
    return count;
}

int MediaModel::videoCount() const
{
    int count = 0;
    for (const auto &item : *m_items)
        count += item.isVideo && item.backup == store::GridItem::Backup::None ? 1 : 0; // capture: server items only
    return count;
}

int MediaModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant MediaModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= count())
        return {};
    const auto &item = (*m_items)[size_t(index.row())];
    switch (role) {
    case FileIdRole:
        return item.fileId;
    case EtagRole:
        return item.etag;
    case IsVideoRole:
        return item.isVideo;
    case IsFavoriteRole:
        return item.isFavorite;
    case DurationRole:
        return item.duration;
    case TimestampRole:
        return item.timestamp;
    default:
        return {};
    }
}

QHash<int, QByteArray> MediaModel::roleNames() const
{
    return {{FileIdRole, "fileId"},         {EtagRole, "etag"},         {IsVideoRole, "isVideo"},
            {IsFavoriteRole, "isFavorite"}, {DurationRole, "duration"}, {TimestampRole, "timestamp"}};
}

qint64 MediaModel::fileIdAt(int index) const
{
    return index >= 0 && index < count() ? (*m_items)[size_t(index)].fileId : 0;
}

int MediaModel::indexOf(qint64 fileId) const
{
    return m_indexByFile.value(fileId, -1);
}

QVariantList MediaModel::fileIds(const QVariantList &indices) const
{
    QVariantList result;
    for (const auto &value : indices) {
        const int i = value.toInt();
        if (i >= 0 && i < count())
            result.append((*m_items)[size_t(i)].fileId);
    }
    return result;
}

QVariantMap MediaModel::get(int index) const
{
    if (index < 0 || index >= count())
        return {};
    const auto &item = (*m_items)[size_t(index)];
    return {{u"fileId"_s, item.fileId},
            {u"etag"_s, item.etag},
            {u"isVideo"_s, item.isVideo},
            {u"isFavorite"_s, item.isFavorite},
            {u"isLivePhoto"_s, item.isLivePhoto},
            {u"duration"_s, item.duration},
            {u"timestamp"_s, item.timestamp},
            {u"mimeType"_s, item.mimeType},
            {u"width"_s, item.width},
            {u"height"_s, item.height},
            {u"collectionPath"_s, item.collectionPath},
            {u"hasPreview"_s, item.hasPreview}};
}

QString MediaModel::previewSource(int index, int bucket) const
{
    if (index < 0 || index >= count())
        return {};
    const auto &item = (*m_items)[size_t(index)];
    if (item.backup != store::GridItem::Backup::None) // capture: a local photo not backed up yet
        return u"image://local/"_s + QString::fromLatin1(QUrl::toPercentEncoding(item.collectionPath, "/")) +
               u"?max="_s + QString::number(bucket);
    return previewUrl(item.fileId, item.etag, bucket, item.mimeType, item.collectionPath, item.hasPreview,
                      m_session ? m_session->pipeline()->renditionTag(item.fileId) : QString());
}

} // namespace ncp::ui
