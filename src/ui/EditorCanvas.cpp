// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditorCanvas.h"

#include <QQuickWindow>
#include <QSGImageNode>

#include <algorithm>

#ifdef NCP_HAVE_EDIT_GPU
#include "edit/EditGpuNode.h"
#endif

namespace ncp::ui {

EditorCanvas::EditorCanvas(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void EditorCanvas::setModel(EditorModel *model)
{
    if (m_model == model)
        return;
    if (m_model)
        disconnect(m_model, nullptr, this, nullptr);
    m_model = model;
    if (m_model) {
        connect(m_model, &EditorModel::imageChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::thumbnailsChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::gpuChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::presetThumbnailsChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::showOriginalChanged, this, &EditorCanvas::refresh);
#ifdef NCP_HAVE_EDIT_GPU
        // edit2: the main canvas draws with the GPU when the scene graph can (Metal, Direct3D, Vulkan, OpenGL).
        if (m_variant.isEmpty() && edit::EditGpuNode::available(window()))
            m_model->setGpuActive(true);
#endif
    }
    refresh();
    Q_EMIT modelChanged();
}

void EditorCanvas::setVariant(const QString &variant)
{
    if (m_variant == variant)
        return;
    m_variant = variant;
    refresh();
    Q_EMIT variantChanged();
}

void EditorCanvas::setFill(bool fill)
{
    if (m_fill == fill)
        return;
    m_fill = fill;
    updatePainted();
    update();
    Q_EMIT variantChanged();
}

void EditorCanvas::refresh()
{
    const bool gpu = m_variant.isEmpty() && m_model && m_model->gpuShowing();
    if (gpu != m_gpu || gpu) {
        m_gpu = gpu;
        m_dirty = true;
        updatePainted();
        update();
        if (gpu)
            return;
    }
    const QImage next = !m_model              ? QImage()
                        : m_variant.isEmpty() ? m_model->displayImage()
                                              : m_model->thumbnail(m_variant);
    if (next.cacheKey() == m_image.cacheKey() && !next.isNull())
        return;
    m_image = next;
    m_dirty = true;
    updatePainted();
    update();
}

void EditorCanvas::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    updatePainted();
    update();
}

void EditorCanvas::updatePainted()
{
    QRectF rect;
    const QSize content = m_gpu && m_model && m_model->gpuPlan() ? m_model->gpuPlan()->outputSize() : m_image.size();
    if (!content.isEmpty() && width() > 0 && height() > 0) {
        const double scale = m_fill ? std::max(width() / content.width(), height() / content.height())
                                    : std::min(width() / content.width(), height() / content.height());
        const QSizeF size(content.width() * scale, content.height() * scale);
        rect = QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
    }
    if (rect != m_painted) {
        m_painted = rect;
        Q_EMIT paintedRectChanged();
    }
}

QSGNode *EditorCanvas::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
#ifdef NCP_HAVE_EDIT_GPU
    // edit2: the GPU preview. The item's node is a plain container whose one child is the GPU or the image node.
    if (m_gpu && m_model && m_model->gpuPlan() && window()) {
        auto *gpuNode =
            old && old->type() == QSGNode::GeometryNodeType ? dynamic_cast<edit::EditGpuNode *>(old) : nullptr;
        if (!gpuNode) {
            delete old;
            gpuNode = new edit::EditGpuNode;
            m_gpuSourceVersion = 0;
            m_gpuPlanShown.reset();
        }
        if (m_gpuSourceVersion != m_model->gpuSourceVersion()) {
            gpuNode->setSource(window(), m_model->gpuSource());
            m_gpuSourceVersion = m_model->gpuSourceVersion();
        }
        if (m_gpuPlanShown != m_model->gpuPlan()) {
            m_gpuPlanShown = m_model->gpuPlan();
            gpuNode->setPlan(window(), *m_gpuPlanShown);
        }
        gpuNode->setRect(m_painted);
        return gpuNode;
    }
    if (old && old->type() == QSGNode::GeometryNodeType && dynamic_cast<edit::EditGpuNode *>(old)) {
        delete old;
        old = nullptr;
    }
#endif
    auto *node = static_cast<QSGImageNode *>(old);
    if (m_image.isNull() || !window()) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = window()->createImageNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
        m_dirty = true;
    }
    if (m_dirty) {
        node->setTexture(window()->createTextureFromImage(m_image));
        m_dirty = false;
    }
    const QRectF bounds(0, 0, width(), height());
    if (m_fill) {
        // Cut to the item: the source part that fills it.
        const QRectF visible = m_painted.intersected(bounds);
        const double sx = m_image.width() / m_painted.width(), sy = m_image.height() / m_painted.height();
        node->setSourceRect(QRectF((visible.x() - m_painted.x()) * sx, (visible.y() - m_painted.y()) * sy,
                                   visible.width() * sx, visible.height() * sy));
        node->setRect(visible);
    } else {
        node->setSourceRect(QRectF(0, 0, m_image.width(), m_image.height()));
        node->setRect(m_painted);
    }
    return node;
}

} // namespace ncp::ui
