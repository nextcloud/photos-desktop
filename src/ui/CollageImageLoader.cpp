// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CollageImageLoader.h"

#include "store/AccountStore.h"

namespace ncp::ui {

void CollageImageLoader::load(core::Session *session, const QList<qint64> &fileIds, int bucket, Done done, int timeoutMs)
{
    if (!session || !session->pipeline() || fileIds.isEmpty()) {
        done({});
        return;
    }
    auto *loader = new CollageImageLoader(session, bucket, std::move(done));
    loader->start(fileIds, timeoutMs);
}

CollageImageLoader::CollageImageLoader(core::Session *session, int bucket, Done done)
    : QObject(session)
    , m_session(session)
    , m_bucket(bucket)
    , m_done(std::move(done))
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, &CollageImageLoader::finish);
}

void CollageImageLoader::start(const QList<qint64> &fileIds, int timeoutMs)
{
    auto *pipeline = m_session->pipeline();
    connect(pipeline, &media::ImagePipeline::loaded, this, [this](const QString &cacheKey) { onLoaded(cacheKey); });
    connect(pipeline, &media::ImagePipeline::failed, this, [this](const QString &cacheKey) { onFailed(cacheKey); });
    for (const qint64 id : fileIds) {
        const auto item = m_session->store().anyItem(id);
        if (!item)
            continue;
        media::ImageKey key;
        key.fileId = id;
        key.etag = item->etag;
        key.bucket = m_bucket;
        key.mimeType = item->mimeType;
        key.hasPreview = item->hasPreview;
        if (item->isCollectionChild())
            key.path = item->path;
        key.edit = pipeline->renditionTag(id);
        const QImage cached = pipeline->cached(key);
        if (!cached.isNull()) {
            m_images.insert(id, cached);
            continue;
        }
        m_pending.insert(key.cacheKey(), id);
        m_keys.insert(key.cacheKey(), key);
    }
    if (m_pending.isEmpty()) {
        finish();
        return;
    }
    m_timeout.start(timeoutMs);
    for (const auto &key : std::as_const(m_keys))
        pipeline->request(key, 10);
}

void CollageImageLoader::onLoaded(const QString &cacheKey)
{
    const auto found = m_pending.constFind(cacheKey);
    if (found == m_pending.constEnd() || !m_session)
        return;
    const QImage image = m_session->pipeline()->cached(m_keys.value(cacheKey));
    if (!image.isNull())
        m_images.insert(*found, image);
    m_pending.erase(found);
    if (m_pending.isEmpty())
        finish();
}

void CollageImageLoader::onFailed(const QString &cacheKey)
{
    if (m_pending.remove(cacheKey) && m_pending.isEmpty())
        finish();
}

void CollageImageLoader::finish()
{
    if (m_finished)
        return;
    m_finished = true;
    m_timeout.stop();
    if (m_session) {
        // A late image the memory cache already has (loaded before the signal was connected).
        for (auto it = m_pending.cbegin(); it != m_pending.cend(); ++it) {
            const QImage image = m_session->pipeline()->cached(m_keys.value(it.key()));
            if (!image.isNull())
                m_images.insert(it.value(), image);
        }
    }
    const auto done = std::move(m_done);
    const auto images = m_images;
    deleteLater();
    if (done)
        done(images);
}

} // namespace ncp::ui
