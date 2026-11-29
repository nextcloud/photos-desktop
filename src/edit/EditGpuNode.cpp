// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditGpuNode.h"

#include <QQuickWindow>
#if QT_CONFIG(opengl)
#include <QOpenGLContext>
#endif
#include <QSGMaterialShader>
#include <QSGRendererInterface>
#include <QSGTexture>

#include <cstring>

namespace ncp::edit {

namespace {
class EditGpuShader : public QSGMaterialShader
{
public:
    EditGpuShader()
    {
        setShaderFileName(VertexStage, QStringLiteral(":/ncp/edit/shaders/editgpu.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/ncp/edit/shaders/editgpu.frag.qsb"));
    }

    bool updateUniformData(RenderState &state, QSGMaterial *newMaterial, QSGMaterial *) override
    {
        QByteArray *buffer = state.uniformData();
        Q_ASSERT(buffer->size() >= EditGpuPlan::uniformBytes);
        if (state.isMatrixDirty()) {
            const QMatrix4x4 m = state.combinedMatrix();
            std::memcpy(buffer->data(), m.constData(), 64);
        }
        if (state.isOpacityDirty()) {
            const float opacity = state.opacity();
            std::memcpy(buffer->data() + 64, &opacity, 4);
        }
        const auto *material = static_cast<EditGpuMaterial *>(newMaterial);
        std::memcpy(buffer->data() + EditGpuPlan::uniformOffset, material->uniforms.data(), sizeof(float) * EditGpuPlan::uniformFloats);
        return true;
    }

    void updateSampledImage(RenderState &state, int binding, QSGTexture **texture, QSGMaterial *newMaterial, QSGMaterial *) override
    {
        auto *material = static_cast<EditGpuMaterial *>(newMaterial);
        QSGTexture *t = binding == 1 ? material->source.get() : binding == 2 ? material->atlas.get() : material->masks.get();
        if (!t)
            return;
        t->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
        *texture = t;
    }
};
} // namespace

EditGpuMaterial::EditGpuMaterial()
{
    setFlag(Blending);
}

EditGpuMaterial::~EditGpuMaterial() = default;

QSGMaterialType *EditGpuMaterial::type() const
{
    static QSGMaterialType type;
    return &type;
}

QSGMaterialShader *EditGpuMaterial::createShader(QSGRendererInterface::RenderMode) const
{
    return new EditGpuShader;
}

int EditGpuMaterial::compare(const QSGMaterial *other) const
{
    // Every canvas has its own pictures: never batched with another.
    return this == other ? 0 : (this < other ? -1 : 1);
}

EditGpuNode::EditGpuNode()
    : m_geometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4)
{
    setGeometry(&m_geometry);
    setMaterial(&m_material);
}

bool EditGpuNode::available(QQuickWindow *window)
{
    if (!window || qEnvironmentVariableIsSet("NCP_EDIT_GPU") && qEnvironmentVariableIntValue("NCP_EDIT_GPU") == 0)
        return false;
    auto *renderer = window->rendererInterface();
    if (!renderer || !QSGRendererInterface::isApiRhiBased(renderer->graphicsApi()))
        return false;
#if QT_CONFIG(opengl)
    // linux-pass: the shaders are baked for GLSL 330 and ES 300 (texelFetch, float tables); older OpenGL drivers
    // would draw nothing, so they keep the CPU render.
    if (renderer->graphicsApi() == QSGRendererInterface::OpenGL) {
        const auto *context = static_cast<QOpenGLContext *>(
            renderer->getResource(window, QSGRendererInterface::OpenGLContextResource));
        if (context) {
            const QSurfaceFormat format = context->format();
            return context->isOpenGLES() ? format.majorVersion() >= 3 : format.version() >= qMakePair(3, 3);
        }
    }
#endif
    return true;
}

namespace {
/// win-verify: the textures carry data, not colours: Qt Quick premultiplies straight-alpha images on upload, which
/// zeroed the masks (four masks in the four channels, the alpha channel 0 below three masks) and bent the tables of
/// the atlas. Marked as premultiplied, the bytes go up as they are, as in the direct QRhi path (test_editgpu).
QImage asIs(const QImage &image)
{
    QImage raw = image;
    switch (image.format()) {
    case QImage::Format_RGBA8888:
        raw.reinterpretAsFormat(QImage::Format_RGBA8888_Premultiplied);
        break;
    case QImage::Format_RGBA16FPx4:
        raw.reinterpretAsFormat(QImage::Format_RGBA16FPx4_Premultiplied);
        break;
    case QImage::Format_RGBA32FPx4:
        raw.reinterpretAsFormat(QImage::Format_RGBA32FPx4_Premultiplied);
        break;
    default:
        break;
    }
    return raw;
}
} // namespace

void EditGpuNode::setSource(QQuickWindow *window, const QImage &image)
{
    m_material.source.reset(window->createTextureFromImage(asIs(image)));
    if (m_material.source)
        m_material.source->setFiltering(QSGTexture::Linear);
    markDirty(DirtyMaterial);
}

void EditGpuNode::setPlan(QQuickWindow *window, const EditGpuPlan &plan)
{
    m_material.uniforms = plan.uniforms();
    m_material.atlas.reset(window->createTextureFromImage(asIs(plan.atlas())));
    if (m_material.atlas)
        m_material.atlas->setFiltering(QSGTexture::Nearest);
    m_material.masks.reset(window->createTextureFromImage(asIs(plan.maskImage())));
    if (m_material.masks)
        m_material.masks->setFiltering(QSGTexture::Linear);
    markDirty(DirtyMaterial);
}

void EditGpuNode::setRect(const QRectF &rect)
{
    QSGGeometry::updateTexturedRectGeometry(&m_geometry, rect, QRectF(0, 0, 1, 1));
    markDirty(DirtyGeometry);
}

} // namespace ncp::edit
