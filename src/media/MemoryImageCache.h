// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The decoded previews in memory (SPEC §5.5, Apple §18.2.4): an LRU with a byte budget that can be told what to keep
// under memory pressure (MemoryPressurePolicy) instead of emptying itself. Not thread-safe; ImagePipeline guards it.
// Ported from photos-apple: PhotosMedia/MemoryImageCache.swift.

#pragma once

#include "domain/CacheImportance.h"

#include <QHash>
#include <QImage>
#include <QString>

#include <functional>
#include <list>

namespace ncp::media {

class MemoryImageCache
{
public:
    // memory-perf: 96 MB (was 192): with decodes at the tile's size that is still several screens of tiles at any zoom.
    explicit MemoryImageCache(qint64 budgetBytes = qint64(96) * 1024 * 1024);

    qint64 budget() const { return m_budget; }
    void setBudget(qint64 bytes);
    qint64 bytes() const { return m_bytes; }
    int count() const { return int(m_index.size()); }

    /// Marks the entry as used.
    const QImage *object(const QString &key);
    bool contains(const QString &key) const { return m_index.contains(key); }
    /// `fileId` and the bucket's long edge are what memory pressure decides by.
    void insert(const QString &key, const QImage &image, qint64 fileId);
    void remove(const QString &key);
    void clear();

    /// Gives back memory under pressure; returns the bytes freed.
    qint64 relieve(domain::MemoryPressurePolicy::Level level, const QSet<qint64> &protectedIds,
                   const domain::MemoryPressurePolicy::Focus &focus);

    /// Keys from the most to the least recently used (tests).
    QStringList keys() const;

    /// memory-perf: told about every entry that leaves the cache (evicted, relieved, removed, cleared).
    using RemovalHandler = std::function<void(const QString &key, qint64 fileId)>;
    void setRemovalHandler(RemovalHandler handler) { m_onRemoval = std::move(handler); }

private:
    struct Entry
    {
        QString key;
        QImage image;
        qint64 fileId = 0;
        qint64 cost = 0;
    };
    void evictToBudget();
    void removed(const Entry &entry) const
    {
        if (m_onRemoval)
            m_onRemoval(entry.key, entry.fileId);
    }

    qint64 m_budget;
    qint64 m_bytes = 0;
    std::list<Entry> m_entries; // front: most recently used
    QHash<QString, std::list<Entry>::iterator> m_index;
    RemovalHandler m_onRemoval;
};

} // namespace ncp::media
