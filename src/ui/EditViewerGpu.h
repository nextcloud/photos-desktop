// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// media-finish: edited photos in the viewer drawn by the GPU renderer of the editor (EditGpuNode, the same shader and
// tables as the CPU path, SPEC §7.15) instead of waiting for the CPU rendition: the unedited preview of the size the
// viewer needs is loaded through the pipeline, the recipe's spatial steps run once on a worker thread
// (EditGpuPlan::sourceStage: removed objects, noise, sharpness), and the colour steps run in the fragment shader
// every frame. Zoom and pan only move the quad. Same availability check as the editor (RHI with GL 3.3 / ES 3, Metal,
// Direct3D 11, Vulkan; `NCP_EDIT_GPU=0` turns it off); without it, for recipes the GPU can't show (more than four
// masks) and while the GPU frame is not ready, the viewer keeps the CPU rendition underneath.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QImage>
#include <QPointer>
#include <QQuickItem>

#include <memory>

namespace ncp::edit {
class EditGpuPlan;
}

namespace ncp::ui {

class EditViewerGpu : public QQuickItem, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(qint64 fileId READ fileId WRITE setFileId NOTIFY fileIdChanged)
    /// The preview size the GPU starts from (1024, or 4096 when the photo is shown large or zoomed).
    Q_PROPERTY(int bucket READ bucket WRITE setBucket NOTIFY bucketChanged)
    /// Changes with the edits (re-reads the recipe).
    Q_PROPERTY(int revision READ revision WRITE setRevision NOTIFY revisionChanged)
    /// The GPU can draw in this window (and is not turned off).
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    /// The GPU takes this photo (available, edited, a recipe it can show): the viewer needs no large CPU rendition.
    Q_PROPERTY(bool engaged READ engaged NOTIFY engagedChanged)
    /// The GPU picture is drawn (the CPU rendition underneath is not needed at this size).
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    /// The bucket of the picture drawn now (0: none).
    Q_PROPERTY(int shownBucket READ shownBucket NOTIFY readyChanged)

public:
    explicit EditViewerGpu(QQuickItem *parent = nullptr);
    ~EditViewerGpu() override;

    qint64 fileId() const { return m_fileId; }
    void setFileId(qint64 fileId);
    int bucket() const { return m_bucket; }
    void setBucket(int bucket);
    int revision() const { return m_revision; }
    void setRevision(int revision);
    bool available() const { return m_available; }
    bool ready() const { return m_ready; }
    bool engaged() const { return m_engaged; }
    int shownBucket() const { return m_ready ? m_shownBucket : 0; }

Q_SIGNALS:
    void sessionChanged();
    void fileIdChanged();
    void bucketChanged();
    void revisionChanged();
    void availableChanged();
    void readyChanged();
    void engagedChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    void releaseResources() override;

private:
    void reload();
    void loadPreview();
    void prepare(const QImage &preview, int bucket);
    void setReady(bool ready);
    void setEngaged(bool engaged);

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    qint64 m_fileId = 0;
    int m_bucket = 1024;
    int m_revision = 0;
    bool m_available = false;
    bool m_ready = false;
    bool m_engaged = false;
    int m_shownBucket = 0;
    QString m_waitingFor; // the pipeline's cache key of the preview asked for
    quint64 m_generation = 0;
    QMetaObject::Connection m_loaded;

    // What the render thread picks up.
    QImage m_source;
    std::shared_ptr<const edit::EditGpuPlan> m_plan;
    quint64 m_sourceVersion = 0;
    quint64 m_sourceShown = 0;
    std::shared_ptr<const edit::EditGpuPlan> m_planShown;
};

} // namespace ncp::ui
