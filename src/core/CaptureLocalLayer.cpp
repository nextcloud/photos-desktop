// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CaptureLocalLayer.h"

#include "backup/BackupLedger.h"

#include <QDir>
#include <QLoggingCategory>
#include <QMimeDatabase>
#include <QMutex>
#include <QSet>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcCaptureLayer, "ncp.capture.layer")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {
QMutex s_mutex;
QString s_database;                                    // guarded by s_mutex
std::shared_ptr<const CaptureLocalLayer::Snapshot> s_snapshot; // guarded by s_mutex
QHash<FileId, int> s_index;                            // guarded by s_mutex
CaptureLocalLayer *s_instance = nullptr;

void publish(const QString &database, std::shared_ptr<const CaptureLocalLayer::Snapshot> snapshot)
{
    QHash<FileId, int> index;
    if (snapshot) {
        index.reserve(qsizetype(snapshot->size()));
        for (int i = 0; i < int(snapshot->size()); ++i)
            index.insert((*snapshot)[size_t(i)].item.fileId, i);
    }
    QMutexLocker lock(&s_mutex);
    s_database = database;
    s_snapshot = std::move(snapshot);
    s_index = std::move(index);
}
} // namespace

CaptureLocalLayer::CaptureLocalLayer(QObject *parent)
    : QObject(parent)
{
    s_instance = this;
    m_throttle.setSingleShot(true);
    m_throttle.setInterval(800);
    connect(&m_throttle, &QTimer::timeout, this, &CaptureLocalLayer::rebuild);
}

CaptureLocalLayer::~CaptureLocalLayer()
{
    if (s_instance == this)
        s_instance = nullptr;
    publish({}, nullptr);
}

CaptureLocalLayer *CaptureLocalLayer::instance()
{
    return s_instance;
}

FileId CaptureLocalLayer::idFor(const QString &sourceId, const QString &relativePath)
{
    quint64 hash = 1469598103934665603ULL;
    const QByteArray key = (sourceId + u'/' + relativePath).toUtf8();
    for (const char c : key) {
        hash ^= quint64(quint8(c));
        hash *= 1099511628211ULL;
    }
    // 53 bits: the id passes through QML (JavaScript numbers are doubles) without losing a digit.
    const qint64 positive = qint64(hash & ((1ULL << 53) - 1));
    return positive == 0 ? -1 : -positive;
}

bool CaptureLocalLayer::appliesTo(const store::MediaFilter &filter)
{
    return filter.source == store::MediaFilter::Source::Timeline && !filter.favoritesOnly;
}

std::vector<store::GridItem> CaptureLocalLayer::merge(const std::vector<store::GridItem> &server, const Snapshot &local,
                                                      const store::MediaFilter &filter)
{
    if (local.empty() || !appliesTo(filter))
        return server;
    // Capture seconds of the server's photos, only needed for files the backup has not checked yet.
    QSet<qint64> serverSeconds;
    if (std::any_of(local.begin(), local.end(), [](const Entry &e) { return !e.checked; })) {
        serverSeconds.reserve(qsizetype(server.size()));
        for (const auto &item : server)
            serverSeconds.insert(qint64(std::floor(item.timestamp)));
    }
    std::vector<store::GridItem> merged;
    merged.reserve(server.size() + local.size());
    auto wanted = [&](const Entry &e) {
        if (filter.kind == store::MediaFilter::Kind::Photos && e.item.isVideo)
            return false;
        if (filter.kind == store::MediaFilter::Kind::Videos && !e.item.isVideo)
            return false;
        return e.checked || !serverSeconds.contains(qint64(std::floor(e.item.timestamp)));
    };
    size_t s = 0, l = 0;
    while (s < server.size() || l < local.size()) {
        if (l < local.size() && (s >= server.size() || local[l].item.timestamp >= server[s].timestamp)) {
            if (wanted(local[l]))
                merged.push_back(local[l].item);
            ++l;
        } else {
            merged.push_back(server[s++]);
        }
    }
    return merged;
}

CaptureLocalLayer::Snapshot CaptureLocalLayer::build(const QString &databasePath, const QStringList &sourceIds,
                                                     const QHash<QString, QString> &roots, const QString &uploadingPath)
{
    Snapshot snapshot;
    if (databasePath.isEmpty() || sourceIds.isEmpty())
        return snapshot;
    std::vector<backup::LedgerEntry> rows;
    try {
        store::AccountStore store(databasePath, store::Database::Mode::ReadOnly);
        backup::BackupLedger ledger(store.db());
        rows = ledger.list(backup::LedgerState::Pending, 1'000'000, sourceIds);
        auto failed = ledger.list(backup::LedgerState::Failed, 1'000'000, sourceIds);
        rows.insert(rows.end(), failed.begin(), failed.end());
    } catch (const store::SqlError &error) {
        qCWarning(lcCaptureLayer) << "ledger:" << error.message();
        return snapshot;
    }
    static const QMimeDatabase mimes;
    snapshot.reserve(rows.size());
    QSet<FileId> seen;
    for (const auto &row : rows) {
        const QString root = roots.value(row.sourceId);
        if (root.isEmpty())
            continue;
        Entry entry;
        entry.path = QDir(root).filePath(row.relativePath);
        entry.sourceId = row.sourceId;
        entry.relativePath = row.relativePath;
        entry.checked = row.checkedAt.has_value() || row.state == backup::LedgerState::Failed;
        auto &item = entry.item;
        item.fileId = idFor(row.sourceId, row.relativePath);
        if (seen.contains(item.fileId))
            continue; // a hash collision drops the second file, it never mixes two up
        seen.insert(item.fileId);
        item.timestamp = row.captureTime.value_or(row.mtime);
        item.etag = u"local-"_s + QString::number(qint64(row.mtime * 1000)) + u'-' + QString::number(row.size);
        item.mimeType = mimes.mimeTypeForFile(row.name(), QMimeDatabase::MatchExtension).name();
        item.isVideo = row.kind == MediaKind::Video;
        item.width = row.pixelWidth.value_or(0);
        item.height = row.pixelHeight.value_or(0);
        item.collectionPath = entry.path;
        item.backup = entry.path == uploadingPath                    ? store::GridItem::Backup::Uploading
                      : row.state == backup::LedgerState::Failed ? store::GridItem::Backup::Failed
                                                                 : store::GridItem::Backup::NotBackedUp;
        snapshot.push_back(std::move(entry));
    }
    std::sort(snapshot.begin(), snapshot.end(), [](const Entry &a, const Entry &b) {
        if (a.item.timestamp != b.item.timestamp)
            return a.item.timestamp > b.item.timestamp;
        return a.item.fileId > b.item.fileId;
    });
    return snapshot;
}

void CaptureLocalLayer::configure(const QString &databasePath, const backup::BackupSettings &settings, bool active)
{
    QStringList ids;
    QHash<QString, QString> roots;
    for (const auto &source : settings.sources) {
        if (!source.enabled)
            continue;
        ids.append(source.id);
        roots.insert(source.id, source.path);
    }
    const bool on = active && settings.enabled && settings.showInLibrary;
    if (databasePath == m_databasePath && ids == m_sourceIds && roots == m_roots && on == m_active)
        return;
    m_databasePath = databasePath;
    m_sourceIds = ids;
    m_roots = roots;
    m_active = on;
    rebuild();
}

void CaptureLocalLayer::setUploading(const QString &absolutePath)
{
    if (absolutePath == m_uploading)
        return;
    m_uploading = absolutePath;
    refresh();
}

void CaptureLocalLayer::refresh()
{
    if (!m_throttle.isActive())
        m_throttle.start();
}

void CaptureLocalLayer::rebuild()
{
    if (!m_active) {
        ++m_generation;
        const bool had = count() > 0;
        publish(m_databasePath, nullptr);
        if (had)
            Q_EMIT changed();
        return;
    }
    if (m_running) {
        m_again = true;
        return;
    }
    m_running = true;
    const auto generation = ++m_generation;
    const QString database = m_databasePath;
    QtConcurrent::run([database, ids = m_sourceIds, roots = m_roots, uploading = m_uploading] {
        return std::make_shared<const Snapshot>(build(database, ids, roots, uploading));
    }).then(this, [this, generation, database](std::shared_ptr<const Snapshot> snapshot) {
        m_running = false;
        if (m_again) {
            m_again = false;
            refresh();
        }
        if (generation != m_generation)
            return;
        publish(database, std::move(snapshot));
        Q_EMIT changed();
    });
}

std::shared_ptr<const CaptureLocalLayer::Snapshot> CaptureLocalLayer::snapshot(const QString &databasePath)
{
    QMutexLocker lock(&s_mutex);
    if (databasePath != s_database)
        return nullptr;
    return s_snapshot;
}

int CaptureLocalLayer::count() const
{
    QMutexLocker lock(&s_mutex);
    return s_snapshot ? int(s_snapshot->size()) : 0;
}

QString CaptureLocalLayer::pathFor(qint64 fileId) const
{
    QMutexLocker lock(&s_mutex);
    const auto it = s_index.constFind(fileId);
    return it == s_index.constEnd() || !s_snapshot ? QString() : (*s_snapshot)[size_t(*it)].path;
}

QStringList CaptureLocalLayer::keysFor(const QVariantList &fileIds) const
{
    QStringList keys;
    QMutexLocker lock(&s_mutex);
    if (!s_snapshot)
        return keys;
    for (const auto &value : fileIds) {
        const auto it = s_index.constFind(value.toLongLong());
        if (it != s_index.constEnd()) {
            const auto &entry = (*s_snapshot)[size_t(*it)];
            keys.append(entry.sourceId + u'\n' + entry.relativePath);
        }
    }
    return keys;
}

int CaptureLocalLayer::localCount(const QVariantList &fileIds) const
{
    int n = 0;
    for (const auto &value : fileIds)
        n += value.toLongLong() < 0;
    return n;
}

} // namespace ncp::core
