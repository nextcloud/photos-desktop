// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShellUploadBatcher.h"

#include <algorithm>

namespace ncp::core {

ShellUploadBatcher::ShellUploadBatcher(Sink sink, int quietMs, int maxWaitMs, QObject *parent)
    : QObject(parent)
    , m_sink(std::move(sink))
    , m_quietMs(quietMs)
    , m_maxWaitMs(maxWaitMs)
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &ShellUploadBatcher::flush);
}

void ShellUploadBatcher::add(const QStringList &paths, const QString &albumName, const QString &folder)
{
    if (paths.isEmpty())
        return;
    if (m_batches.empty())
        m_since.start();
    auto it = std::find_if(m_batches.begin(), m_batches.end(),
                           [&](const Batch &batch) { return batch.albumName == albumName && batch.folder == folder; });
    if (it == m_batches.end()) {
        m_batches.push_back({{}, albumName, folder});
        it = std::prev(m_batches.end());
    }
    for (const auto &path : paths) {
        if (!it->paths.contains(path))
            it->paths.append(path);
    }
    const qint64 left = m_maxWaitMs - m_since.elapsed();
    m_timer.start(int(std::clamp<qint64>(left, 0, m_quietMs)));
}

void ShellUploadBatcher::flush()
{
    m_timer.stop();
    auto batches = std::move(m_batches);
    m_batches.clear();
    for (const auto &batch : batches) {
        if (m_sink)
            m_sink(batch.paths, batch.albumName, batch.folder);
    }
}

} // namespace ncp::core
