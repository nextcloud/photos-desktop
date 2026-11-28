// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditViewerGpu.h"

#include "edit/EditGpuPlan.h"
#include "edit/EditLibrary.h"
#include "media/ImagePipeline.h"

#ifdef NCP_HAVE_EDIT_GPU
#include "edit/EditGpuNode.h"
#endif

#include <QLoggingCategory>
#include <QQuickWindow>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcEditViewerGpu, "ncp.edit.viewergpu")

namespace ncp::ui {

namespace {
struct Prepared
{
    QImage source;
    std::shared_ptr<const edit::EditGpuPlan> plan;
};
} // namespace

EditViewerGpu::EditViewerGpu(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

EditViewerGpu::~EditViewerGpu() = default;

void EditViewerGpu::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    disconnect(m_loaded);
    m_session = session;
    if (m_session) {
        m_loaded = connect(m_session->pipeline(), &media::ImagePipeline::loaded, this, [this](const QString &key, qint64 fileId) {
            if (fileId == m_fileId && !m_waitingFor.isEmpty() && key == m_waitingFor)
                loadPreview();
        });
    }
    Q_EMIT sessionChanged();
    reload();
}

void EditViewerGpu::setFileId(qint64 fileId)
{
    if (m_fileId == fileId)
        return;
    m_fileId = fileId;
    Q_EMIT fileIdChanged();
    reload();
}

void EditViewerGpu::setBucket(int bucket)
{
    if (m_bucket == bucket)
        return;
    m_bucket = bucket;
    Q_EMIT bucketChanged();
    // A larger picture replaces the one shown when it is ready; a smaller one is not needed.
    if (m_bucket > m_shownBucket)
        loadPreview();
}

void EditViewerGpu::setRevision(int revision)
{
    if (m_revision == revision)
        return;
    m_revision = revision;
    Q_EMIT revisionChanged();
    reload();
}

void EditViewerGpu::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange) {
        bool available = false;
#ifdef NCP_HAVE_EDIT_GPU
        available = value.window && edit::EditGpuNode::available(value.window);
#endif
        if (available != m_available) {
            m_available = available;
            Q_EMIT availableChanged();
            reload();
        }
    }
}

void EditViewerGpu::releaseResources()
{
    m_sourceShown = 0;
    m_planShown.reset();
}

void EditViewerGpu::setReady(bool ready)
{
    if (m_ready == ready)
        return;
    m_ready = ready;
    Q_EMIT readyChanged();
}

void EditViewerGpu::setEngaged(bool engaged)
{
    if (m_engaged == engaged)
        return;
    m_engaged = engaged;
    Q_EMIT engagedChanged();
}

void EditViewerGpu::reload()
{
    ++m_generation;
    m_shownBucket = 0;
    m_waitingFor.clear();
    m_source = {};
    m_plan.reset();
    setReady(false);
    setEngaged(false);
    update();
    loadPreview();
}

void EditViewerGpu::loadPreview()
{
    if (!m_available || !m_session || m_fileId <= 0 || !m_session->edits() || !m_session->edits()->hasEdit(m_fileId))
        return;
    const auto recipe = m_session->edits()->recipe(m_fileId);
    if (!recipe || !edit::EditGpuPlan::supports(*recipe))
        return; // the CPU rendition stays
    setEngaged(true);
    std::optional<MediaItem> item;
    try {
        item = m_session->store().anyItem(m_fileId);
    } catch (const store::SqlError &) {
    }
    if (!item)
        return;
    // The unedited preview (no edit tag): the GPU applies the recipe itself.
    media::ImageKey key{item->fileId, item->etag, m_bucket};
    key.mimeType = item->mimeType;
    key.hasPreview = item->hasPreview;
    if (item->isCollectionChild())
        key.path = item->path;
    auto *pipeline = m_session->pipeline();
    const QImage preview = pipeline->cached(key);
    if (preview.isNull()) {
        m_waitingFor = key.cacheKey();
        pipeline->request(key, 2);
        return;
    }
    m_waitingFor.clear();
    prepare(preview, m_bucket);
}

void EditViewerGpu::prepare(const QImage &preview, int bucket)
{
    const auto recipe = m_session->edits()->recipe(m_fileId);
    if (!recipe)
        return;
    const quint64 generation = m_generation;
    const edit::EditRecipe copy = *recipe;
    // The spatial steps on a worker thread; everything else is the shader's.
    QtConcurrent::run([preview, copy] {
        edit::FloatImage picture = edit::FloatImage::fromImage(preview);
        if (!copy.retouch.empty())
            edit::EditRenderer::applyRetouch(picture, copy.retouch);
        Prepared prepared;
        prepared.source = edit::EditGpuPlan::textureImage(edit::EditGpuPlan::sourceStage(picture, copy));
        prepared.plan = std::make_shared<const edit::EditGpuPlan>(copy, QSize(picture.width, picture.height), true, picture,
                                                                  edit::DefaultMaskProvider::shared().get());
        return prepared;
    }).then(this, [this, generation, bucket](const Prepared &prepared) {
        if (generation != m_generation || bucket < m_shownBucket)
            return;
        if (prepared.source.isNull()) {
            setEngaged(m_ready); // nothing to draw: the CPU rendition again
            return;
        }
        m_source = prepared.source;
        m_plan = prepared.plan;
        ++m_sourceVersion;
        m_shownBucket = bucket;
        qCDebug(lcEditViewerGpu) << "GPU picture of" << m_fileId << "from the" << bucket << "preview";
        setReady(true);
        update();
    });
}

QSGNode *EditViewerGpu::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
#ifdef NCP_HAVE_EDIT_GPU
    if (!m_ready || !m_plan || m_source.isNull() || !window() || width() <= 0 || height() <= 0) {
        delete old;
        m_sourceShown = 0;
        m_planShown.reset();
        return nullptr;
    }
    auto *node = static_cast<edit::EditGpuNode *>(old);
    if (!node) {
        node = new edit::EditGpuNode;
        m_sourceShown = 0;
        m_planShown.reset();
    }
    if (m_sourceShown != m_sourceVersion) {
        node->setSource(window(), m_source);
        m_sourceShown = m_sourceVersion;
    }
    if (m_planShown != m_plan) {
        node->setPlan(window(), *m_plan);
        m_planShown = m_plan;
    }
    // The viewer sizes this item to the edited picture's shape: the quad fills it, zoom and pan only move it.
    node->setRect(QRectF(0, 0, width(), height()));
    return node;
#else
    delete old;
    return nullptr;
#endif
}

} // namespace ncp::ui
