// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosMedia/MemoryImageCache.swift.

#include "MemoryImageCache.h"

namespace ncp::media {

MemoryImageCache::MemoryImageCache(qint64 budgetBytes)
    : m_budget(budgetBytes)
{
}

void MemoryImageCache::setBudget(qint64 bytes)
{
    m_budget = bytes;
    evictToBudget();
}

const QImage *MemoryImageCache::object(const QString &key)
{
    const auto found = m_index.find(key);
    if (found == m_index.end())
        return nullptr;
    m_entries.splice(m_entries.begin(), m_entries, found.value());
    return &m_entries.front().image;
}

void MemoryImageCache::insert(const QString &key, const QImage &image, qint64 fileId)
{
    remove(key);
    const qint64 cost = std::max<qint64>(1, image.sizeInBytes());
    m_entries.push_front({key, image, fileId, cost});
    m_index.insert(key, m_entries.begin());
    m_bytes += cost;
    evictToBudget();
}

void MemoryImageCache::remove(const QString &key)
{
    const auto found = m_index.find(key);
    if (found == m_index.end())
        return;
    m_bytes -= found.value()->cost;
    const Entry entry = *found.value();
    m_entries.erase(found.value());
    m_index.erase(found);
    removed(entry);
}

void MemoryImageCache::clear()
{
    for (const Entry &entry : m_entries)
        removed(entry);
    m_entries.clear();
    m_index.clear();
    m_bytes = 0;
}

void MemoryImageCache::evictToBudget()
{
    // The newest entry always stays, even when it alone is over the budget (a 4096 px decode being looked at).
    while (m_bytes > m_budget && m_entries.size() > 1) {
        const Entry last = m_entries.back();
        m_bytes -= last.cost;
        m_index.remove(last.key);
        m_entries.pop_back();
        removed(last);
    }
}

qint64 MemoryImageCache::relieve(domain::MemoryPressurePolicy::Level level, const QSet<qint64> &protectedIds,
                                 const domain::MemoryPressurePolicy::Focus &focus)
{
    std::vector<domain::MemoryPressurePolicy::Entry> entries;
    entries.reserve(m_entries.size());
    for (const Entry &entry : m_entries)
        entries.push_back({entry.fileId, std::max(entry.image.width(), entry.image.height()), entry.cost});
    const auto keep = domain::MemoryPressurePolicy::survivors(entries, level, m_budget, protectedIds, focus);
    qint64 freed = 0;
    size_t index = 0;
    for (auto it = m_entries.begin(); it != m_entries.end(); ++index) {
        if (keep[index]) {
            ++it;
            continue;
        }
        freed += it->cost;
        m_bytes -= it->cost;
        m_index.remove(it->key);
        const Entry entry = *it;
        it = m_entries.erase(it);
        removed(entry);
    }
    return freed;
}

QStringList MemoryImageCache::keys() const
{
    QStringList result;
    for (const Entry &entry : m_entries)
        result.append(entry.key);
    return result;
}

} // namespace ncp::media
