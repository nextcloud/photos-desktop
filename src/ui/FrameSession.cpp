// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FrameSession.h"

#include "AmbientQueries.h"
#include "domain/AmbientRotation.h"
#include "media/ImagePipeline.h"
#include "platform/AmbientDesktop.h"
#include "PreviewUrl.h"

#include <QDateTime>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

#include <numeric>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcFrame, "ncp.frame")

namespace ncp::ui {

FrameSession::FrameSession(QObject *parent)
    : QObject(parent)
{
}

FrameSession::~FrameSession() = default;

void FrameSession::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void FrameSession::setSource(const QString &source)
{
    if (m_source == source)
        return;
    m_source = source;
    Q_EMIT sourceChanged();
    reload();
}

void FrameSession::setKey(const QString &key)
{
    if (m_key == key)
        return;
    m_key = key;
    Q_EMIT sourceChanged();
    reload();
}

void FrameSession::setShuffle(bool value)
{
    if (m_shuffle == value)
        return;
    m_shuffle = value;
    Q_EMIT sourceChanged();
    reload();
}

void FrameSession::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    if (active)
        m_awake = std::make_unique<platform::FrameAwake>(tr("Showing a photo frame"));
    else
        m_awake.reset();
    Q_EMIT activeChanged();
}

bool FrameSession::keepingAwake() const
{
    return m_awake && m_awake->isHeld();
}

void FrameSession::reload()
{
    if (!m_session) {
        m_slides.clear();
        m_ready = false;
        Q_EMIT loaded();
        return;
    }
    const QString path = m_session->databasePath();
    const QString source = m_source;
    const QString key = m_key;
    const bool shuffle = m_shuffle;
    const auto generation = ++m_generation;
    QtConcurrent::run([path, source, key, shuffle]() -> std::vector<Slide> {
        std::vector<Slide> slides;
        try {
            const auto photos = AmbientQueries::photos(AmbientQueries::reader(path), source, key, 1000);
            std::vector<int> order(photos.size());
            std::iota(order.begin(), order.end(), 0);
            if (shuffle) {
                // A new order every day, the same all day long.
                const QString seed = source + u':' + key + u':' + QDate::currentDate().toString(Qt::ISODate);
                order = domain::AmbientRotation::shuffledOrder(int(photos.size()), domain::AmbientRotation::seed(seed));
            }
            for (const int index : order) {
                const auto &photo = photos[size_t(index)];
                slides.push_back({photo.fileId, photo.etag, photo.mimeType, photo.collectionPath, photo.hasPreview});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcFrame) << "photo frame:" << error.message();
        }
        return slides;
    }).then(this, [this, generation](std::vector<Slide> slides) {
        if (generation != m_generation)
            return;
        m_slides = std::move(slides);
        m_ready = true;
        Q_EMIT loaded();
    });
}

QString FrameSession::sourceFor(const Slide &slide, int bucket) const
{
    return previewUrl(slide.fileId, slide.etag, bucket, slide.mimeType, slide.collectionPath, slide.hasPreview,
                      m_session ? m_session->pipeline()->renditionTag(slide.fileId) : QString());
}

QString FrameSession::sourceAt(int index) const
{
    if (m_slides.empty() || !m_session)
        return {};
    const auto &slide = m_slides[size_t(((index % count()) + count()) % count())];
    // The largest preview already on disk (offline), else the 4096 one from the server.
    const QString cache = m_session->pipeline()->cacheDirectory();
    for (const int bucket : {4096, 1024}) {
        media::ImageKey key;
        key.fileId = slide.fileId;
        key.etag = slide.etag;
        key.bucket = bucket;
        if (QFileInfo::exists(media::CachePaths::preview(cache, key)))
            return sourceFor(slide, bucket);
    }
    return sourceFor(slide, 4096);
}

QString FrameSession::fallbackAt(int index, int failedBucket) const
{
    if (m_slides.empty())
        return {};
    const auto &slide = m_slides[size_t(((index % count()) + count()) % count())];
    if (failedBucket > 1024)
        return sourceFor(slide, 1024);
    if (failedBucket > 256)
        return sourceFor(slide, 256);
    return {};
}

qint64 FrameSession::fileIdAt(int index) const
{
    if (m_slides.empty())
        return 0;
    return m_slides[size_t(((index % count()) + count()) % count())].fileId;
}

} // namespace ncp::ui
