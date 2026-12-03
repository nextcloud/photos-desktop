// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The scene-graph node of the GPU edit renderer (SPEC §7.15): a quad drawn with shaders/editgpu.{vert,frag} from an
// EditGpuPlan and its source picture. Used by the editor's canvas while editing; needs an RHI-based scene graph
// (`EditGpuNode::available`), otherwise the canvas shows the CPU render.

#pragma once

#include "EditGpuPlan.h"

#include <QSGGeometryNode>
#include <QSGMaterial>

#include <memory>

class QQuickWindow;
class QSGTexture;

namespace ncp::edit {

class EditGpuMaterial : public QSGMaterial
{
public:
    EditGpuMaterial();
    ~EditGpuMaterial() override;
    QSGMaterialType *type() const override;
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode mode) const override;
    int compare(const QSGMaterial *other) const override;

    std::array<float, EditGpuPlan::uniformFloats> uniforms{};
    std::unique_ptr<QSGTexture> source;
    std::unique_ptr<QSGTexture> atlas;
    std::unique_ptr<QSGTexture> masks;
};

class EditGpuNode : public QSGGeometryNode
{
public:
    EditGpuNode();
    /// The window's scene graph can draw this node (RHI-based, not the software renderer; NCP_EDIT_GPU=0 turns it off).
    static bool available(QQuickWindow *window);
    /// A new source picture (the source stage, as EditGpuPlan::textureImage).
    void setSource(QQuickWindow *window, const QImage &image);
    void setPlan(QQuickWindow *window, const EditGpuPlan &plan);
    void setRect(const QRectF &rect);

private:
    EditGpuMaterial m_material;
    QSGGeometry m_geometry;
};

} // namespace ncp::edit
