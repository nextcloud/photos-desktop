// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The GPU edit renderer against the CPU reference renderer (SPEC §7.15): the editor's shaders (editgpu.vert/.frag) run
// headless through QRhi — Metal on the Mac, Direct3D 11 on Windows, OpenGL elsewhere — on the golden-render pictures,
// and the result is compared with EditRenderer by CIEDE2000. Where no GPU API can be created (a CI machine without a
// display or software GL) the test is skipped and says so (NCP_REQUIRE_GPU=1 makes that a failure: the Windows CI
// job, where Direct3D 11 runs on WARP). win-verify: the same through the scene graph (EditGpuNode in a QQuickWindow,
// as the editor's canvas and the viewer draw it), and QSG_RHI_PREFER_SOFTWARE_RENDERER=1 asks QRhi for the software
// adapter (WARP).

#include "edit/EditColor.h"
#include "edit/EditGpuNode.h"
#include "edit/EditGpuPlan.h"
#include "edit/EditRecipe.h"
#include "edit/EditRenderer.h"

#include <QFile>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QPainter>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTest>

#include <rhi/qrhi.h>

#include <cstring>
#include <memory>

using namespace ncp::edit;
using namespace Qt::StringLiterals;

namespace {

QString fixtures()
{
    return QFINDTESTDATA("fixtures/edit-golden");
}

/// A recipe from JSON written with single quotes (moc cannot read raw string literals).
EditRecipe recipeFrom(const char *json)
{
    QJsonObject object = QJsonDocument::fromJson(QByteArray(json).replace('\'', '"')).object();
    object.insert(u"format", EditRecipe::format);
    object.insert(u"version", 2);
    return *EditRecipe::parse(object).recipe;
}

QShader shader(const QString &name)
{
    QFile file(QStringLiteral(":/ncp/edit/shaders/") + name);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QShader::fromSerialized(file.readAll());
}

/// win-verify: the editor's canvas and the viewer in small: one EditGpuNode filling the item.
class GpuNodeItem : public QQuickItem
{
public:
    GpuNodeItem(const QImage &source, const EditGpuPlan &plan)
        : m_source(source)
        , m_plan(plan)
    {
        setFlag(ItemHasContents);
    }
    bool drawn = false;
    bool available = false;

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override
    {
        available = EditGpuNode::available(window());
        if (!available)
            return nullptr;
        auto *node = static_cast<EditGpuNode *>(old);
        if (!node) {
            node = new EditGpuNode;
            node->setSource(window(), m_source);
            node->setPlan(window(), m_plan);
        }
        node->setRect(boundingRect());
        drawn = true;
        return node;
    }

private:
    QImage m_source;
    EditGpuPlan m_plan;
};

} // namespace

/// Skipped where there is no GPU API; a failure where one is required (NCP_REQUIRE_GPU=1).
#define skipOrFail(message)                                                                                            \
    do {                                                                                                               \
        if (qEnvironmentVariableIntValue("NCP_REQUIRE_GPU") == 1)                                                      \
            QFAIL(message);                                                                                            \
        QSKIP(message);                                                                                                \
    } while (false)

namespace {

QImage overBlack(const QImage &image)
{
    QImage result(image.size(), QImage::Format_RGBX8888);
    result.fill(Qt::black);
    QPainter painter(&result);
    painter.drawImage(0, 0, image);
    return result;
}

} // namespace

class TestEditGpu : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void planGeometry();
    void gpuMatchesCpu_data();
    void gpuMatchesCpu();
    void sceneGraphMatchesCpu_data();
    void sceneGraphMatchesCpu();
    void cleanupTestCase();

private:
    QImage renderGpu(const QImage &input, const EditRecipe &recipe);

    std::unique_ptr<QOffscreenSurface> m_surface;
    std::unique_ptr<QRhi> m_rhi;
    QString m_backend;
};

void TestEditGpu::initTestCase()
{
    // win-verify: the software adapter (WARP on Windows) when asked for, as Qt Quick does.
    const QRhi::Flags flags = qEnvironmentVariableIntValue("QSG_RHI_PREFER_SOFTWARE_RENDERER") == 1 ? QRhi::PreferSoftwareRenderer
                                                                                                    : QRhi::Flags();
#if defined(Q_OS_MACOS)
    QRhiMetalInitParams params;
    m_rhi.reset(QRhi::create(QRhi::Metal, &params, flags));
    m_backend = QStringLiteral("Metal");
#elif defined(Q_OS_WIN)
    QRhiD3D11InitParams params;
    m_rhi.reset(QRhi::create(QRhi::D3D11, &params, flags));
    m_backend = QStringLiteral("Direct3D 11");
#endif
#if QT_CONFIG(opengl)
    if (!m_rhi) {
        // The shaders are baked for GLSL 330 and ES 300: ask for such a context (the offscreen platform under X11
        // otherwise reports GL 2 and the GL backend looks for GLSL 120).
        QRhiGles2InitParams glParams;
        if (QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGL) {
            glParams.format.setVersion(3, 3);
            glParams.format.setProfile(QSurfaceFormat::CoreProfile);
        }
        m_surface.reset(QRhiGles2InitParams::newFallbackSurface(glParams.format));
        glParams.fallbackSurface = m_surface.get();
        m_rhi.reset(QRhi::create(QRhi::OpenGLES2, &glParams, flags));
        m_backend = QStringLiteral("OpenGL");
    }
#endif
    if (m_rhi)
        qInfo("GPU backend: %s (%s)", qPrintable(m_backend), m_rhi->driverInfo().deviceName.constData());
}

void TestEditGpu::planGeometry()
{
    // Without geometry the output uv is the source uv; a quarter turn clockwise maps the output's top left to the
    // source's bottom left (EDIT-FORMAT §4.8). Runs without a GPU.
    const EditGpuPlan plain(EditRecipe(), QSize(400, 300), true);
    QCOMPARE(plain.outputSize(), QSize(400, 300));
    QCOMPARE(plain.geometry().map(QPointF(0.25, 0.75)), QPointF(0.25, 0.75));
    const EditGpuPlan turned(recipeFrom("{'geometry': {'rotation': 1}}"), QSize(400, 300), true);
    QCOMPARE(turned.outputSize(), QSize(300, 400));
    const QPointF topLeft = turned.geometry().map(QPointF(0, 0));
    QVERIFY(std::abs(topLeft.x()) < 1e-9 && std::abs(topLeft.y() - 1) < 1e-9);
    const EditGpuPlan cropped(recipeFrom("{'geometry': {'crop': {'x': 0.5, 'y': 0, 'width': 0.5, 'height': 0.5}}}"),
                              QSize(400, 300), true);
    QCOMPARE(cropped.geometry().map(QPointF(0, 0)), QPointF(0.5, 0));
    QCOMPARE(cropped.geometry().map(QPointF(1, 1)), QPointF(1, 0.5));
    // Masks beyond four go to the CPU.
    QVERIFY(EditGpuPlan::supports(EditRecipe()));
}

QImage TestEditGpu::renderGpu(const QImage &input, const EditRecipe &recipe)
{
    const FloatImage source = FloatImage::fromImage(input);
    const EditGpuPlan plan(recipe, input.size(), true, source, DefaultMaskProvider::shared().get());
    const QImage sourceImage = EditGpuPlan::textureImage(EditGpuPlan::sourceStage(source, recipe));
    const QSize size = plan.outputSize();

    std::unique_ptr<QRhiTexture> target(m_rhi->newTexture(QRhiTexture::RGBA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    target->create();
    std::unique_ptr<QRhiTextureRenderTarget> rt(m_rhi->newTextureRenderTarget({target.get()}));
    std::unique_ptr<QRhiRenderPassDescriptor> pass(rt->newCompatibleRenderPassDescriptor());
    rt->setRenderPassDescriptor(pass.get());
    rt->create();

    const auto upload = [&](QRhiTexture::Format format, const QImage &image) {
        std::unique_ptr<QRhiTexture> texture(m_rhi->newTexture(format, image.size()));
        texture->create();
        return texture;
    };
    auto sourceTexture = upload(QRhiTexture::RGBA16F, sourceImage);
    auto atlasTexture = upload(QRhiTexture::RGBA32F, plan.atlas());
    auto maskTexture = upload(QRhiTexture::RGBA8, plan.maskImage());
    std::unique_ptr<QRhiSampler> linear(m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                                          QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    linear->create();
    std::unique_ptr<QRhiSampler> nearest(m_rhi->newSampler(QRhiSampler::Nearest, QRhiSampler::Nearest, QRhiSampler::None,
                                                           QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    nearest->create();

    // A quad in OpenGL-style clip space (y up); uv (0, 0) at the top left.
    const float vertices[] = {-1, 1, 0, 0, -1, -1, 0, 1, 1, 1, 1, 0, 1, -1, 1, 1};
    std::unique_ptr<QRhiBuffer> vbuf(m_rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof(vertices)));
    vbuf->create();
    std::unique_ptr<QRhiBuffer> ubuf(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, EditGpuPlan::uniformBytes));
    ubuf->create();

    std::unique_ptr<QRhiShaderResourceBindings> srb(m_rhi->newShaderResourceBindings());
    srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, ubuf.get()),
                      QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, sourceTexture.get(), linear.get()),
                      QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, atlasTexture.get(), nearest.get()),
                      QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, maskTexture.get(), linear.get())});
    srb->create();

    std::unique_ptr<QRhiGraphicsPipeline> pipeline(m_rhi->newGraphicsPipeline());
    pipeline->setShaderStages({{QRhiShaderStage::Vertex, shader(QStringLiteral("editgpu.vert.qsb"))},
                               {QRhiShaderStage::Fragment, shader(QStringLiteral("editgpu.frag.qsb"))}});
    pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
    QRhiVertexInputLayout layout;
    layout.setBindings({{4 * sizeof(float)}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}, {0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float)}});
    pipeline->setVertexInputLayout(layout);
    pipeline->setShaderResourceBindings(srb.get());
    pipeline->setRenderPassDescriptor(pass.get());
    if (!pipeline->create())
        return {};

    QRhiCommandBuffer *cb = nullptr;
    if (m_rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess)
        return {};
    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    updates->uploadStaticBuffer(vbuf.get(), vertices);
    QByteArray uniforms(EditGpuPlan::uniformBytes, 0);
    const QMatrix4x4 matrix = m_rhi->clipSpaceCorrMatrix();
    std::memcpy(uniforms.data(), matrix.constData(), 64);
    const float opacity = 1;
    std::memcpy(uniforms.data() + 64, &opacity, 4);
    std::memcpy(uniforms.data() + EditGpuPlan::uniformOffset, plan.uniforms().data(), sizeof(float) * EditGpuPlan::uniformFloats);
    updates->updateDynamicBuffer(ubuf.get(), 0, EditGpuPlan::uniformBytes, uniforms.constData());
    const auto uploadImage = [&](QRhiTexture *texture, const QImage &image) {
        QRhiTextureSubresourceUploadDescription description(image.constBits(), quint32(image.sizeInBytes()));
        description.setDataStride(quint32(image.bytesPerLine()));
        updates->uploadTexture(texture, QRhiTextureUploadDescription({0, 0, description}));
    };
    uploadImage(sourceTexture.get(), sourceImage);
    uploadImage(atlasTexture.get(), plan.atlas());
    uploadImage(maskTexture.get(), plan.maskImage().convertToFormat(QImage::Format_RGBA8888));

    cb->beginPass(rt.get(), Qt::black, {1.0f, 0}, updates);
    cb->setGraphicsPipeline(pipeline.get());
    cb->setViewport({0, 0, float(size.width()), float(size.height())});
    cb->setShaderResources();
    const QRhiCommandBuffer::VertexInput input0(vbuf.get(), 0);
    cb->setVertexInput(0, 1, &input0);
    cb->draw(4);
    QRhiReadbackResult result;
    QRhiResourceUpdateBatch *readback = m_rhi->nextResourceUpdateBatch();
    readback->readBackTexture({target.get()}, &result);
    cb->endPass(readback);
    m_rhi->endOffscreenFrame();

    QImage image(reinterpret_cast<const uchar *>(result.data.constData()), result.pixelSize.width(), result.pixelSize.height(),
                 QImage::Format_RGBA8888_Premultiplied);
    image = image.copy();
    if (m_rhi->isYUpInFramebuffer())
        image = image.flipped(Qt::Vertical);
    return overBlack(image);
}

void TestEditGpu::gpuMatchesCpu_data()
{
    QTest::addColumn<QString>("picture");
    QTest::addColumn<QByteArray>("recipe");
    QTest::addColumn<double>("maxLimit");
    QTest::addColumn<int>("border");
    QTest::newRow("tones") << QStringLiteral("chart")
                           << QByteArray("{'adjustments': {'exposure': 0.3, 'contrast': 1.2, 'brightness': 0.05, 'saturation': 1.2, 'highlights': 0.4, 'shadows': 0.5, 'vibrance': 0.4, 'warmth': 0.3, 'tint': -0.2}}")
                           << 1.5 << 0;
    QTest::newRow("curves-mixer-filter") << QStringLiteral("chart")
                                         << QByteArray("{'curves': {'rgb': [[0, 0], [0.25, 0.2], [0.75, 0.82], [1, 1]], 'red': [[0, 0.05], [1, 1]]}, 'colorMixer': {'blue': {'saturation': 0.4, 'luminance': -0.3}, 'orange': {'hue': -0.3}}, 'filter': 'vividWarm'}")
                                         << 1.5 << 0;
    QTest::newRow("vignette-geometry") << QStringLiteral("scene")
                                       << QByteArray("{'adjustments': {'vignette': 1.2, 'vibrance': -0.5}, 'geometry': {'rotation': 1, 'flipped': true, 'crop': {'x': 0.1, 'y': 0.05, 'width': 0.8, 'height': 0.7}}}")
                                       << 1.5 << 0;
    QTest::newRow("sky-mask") << QStringLiteral("scene")
                              << QByteArray("{'masks': [{'target': 'sky', 'adjustments': {'exposure': -0.6, 'saturation': 1.3, 'highlights': 0.6}}, {'target': 'sky', 'inverted': true, 'adjustments': {'warmth': 0.4}}]}")
                              << 1.5 << 0;
    // Straightened: the edge pixels Core Image covers in part are drawn whole on the GPU (left out of the comparison);
    // the GPU's bilinear filtering (weights in 1/256 steps) differs at a few high-contrast edges under Noir.
    QTest::newRow("straighten") << QStringLiteral("scene") << QByteArray("{'geometry': {'straighten': -6}, 'filter': 'noir'}") << 10.0 << 1;
    // Sharpness is applied before the colour steps on the GPU (after the filter on the CPU).
    QTest::newRow("sharpness") << QStringLiteral("scene") << QByteArray("{'adjustments': {'sharpness': 0.8, 'contrast': 1.2}}") << 6.0 << 0;
}

void TestEditGpu::gpuMatchesCpu()
{
    if (!m_rhi)
        skipOrFail("No GPU API can be created on this machine (no display or no GPU driver): the GPU renderer is not tested here.");
    QFETCH(QString, picture);
    QFETCH(QByteArray, recipe);
    QFETCH(double, maxLimit);
    QFETCH(int, border);
    const QImage input(fixtures() + QStringLiteral("/input/") + picture + QStringLiteral(".png"));
    QVERIFY(!input.isNull());
    const EditRecipe edit = recipeFrom(recipe.constData());
    const QImage gpu = renderGpu(input, edit);
    QVERIFY2(!gpu.isNull(), "the GPU pipeline could not be created");
    const QImage cpu = overBlack(EditRenderer::render(input, edit));
    QCOMPARE(gpu.size(), cpu.size());
    const QRect inside = gpu.rect().adjusted(border, border, -border, -border);
    const ImageDifference difference = compareImages(gpu.copy(inside), cpu.copy(inside));
    qInfo("%-22s mean %.3f p99 %.3f max %.3f", QTest::currentDataTag(), difference.mean, difference.p99, difference.max);
    QVERIFY2(difference.mean <= 0.5, qPrintable(QStringLiteral("mean ΔE %1").arg(difference.mean)));
    QVERIFY2(difference.max <= maxLimit, qPrintable(QStringLiteral("max ΔE %1").arg(difference.max)));
}

void TestEditGpu::sceneGraphMatchesCpu_data()
{
    QTest::addColumn<QString>("picture");
    QTest::addColumn<QByteArray>("recipe");
    QTest::newRow("tones") << QStringLiteral("chart")
                           << QByteArray("{'adjustments': {'exposure': 0.3, 'contrast': 1.2, 'saturation': 1.2, 'warmth': 0.3}, 'filter': 'vividWarm'}");
    QTest::newRow("sky-mask-geometry") << QStringLiteral("scene")
                                       << QByteArray("{'masks': [{'target': 'sky', 'adjustments': {'exposure': -0.6}}], 'geometry': {'rotation': 1}}");
}

void TestEditGpu::sceneGraphMatchesCpu()
{
    // win-verify: the editor's canvas and the viewer draw through Qt Quick's scene graph (EditGpuNode): Direct3D 11 on
    // Windows, Metal on the Mac. The window is never shown: grabWindow() renders it offscreen.
    if (!m_rhi)
        skipOrFail("No GPU API can be created on this machine: the scene-graph path is not tested here.");
    QFETCH(QString, picture);
    QFETCH(QByteArray, recipe);
    const QImage input(fixtures() + QStringLiteral("/input/") + picture + QStringLiteral(".png"));
    QVERIFY(!input.isNull());
    const EditRecipe edit = recipeFrom(recipe.constData());
    const FloatImage source = FloatImage::fromImage(input);
    const EditGpuPlan plan(edit, input.size(), true, source, DefaultMaskProvider::shared().get());
    const QImage sourceImage = EditGpuPlan::textureImage(EditGpuPlan::sourceStage(source, edit));

    QQuickWindow window;
    window.setColor(Qt::black);
    const QSize size = plan.outputSize();
    window.resize(size);
    auto *item = new GpuNodeItem(sourceImage, plan);
    item->setParentItem(window.contentItem());
    item->setSize(size);
    QString error;
    connect(&window, &QQuickWindow::sceneGraphError, this, [&error](QQuickWindow::SceneGraphError, const QString &message) { error = message; });
    QImage gpu = window.grabWindow();
    if (gpu.isNull())
        skipOrFail(qPrintable(QStringLiteral("The scene graph cannot render offscreen here: %1").arg(error)));
    const auto api = window.rendererInterface() ? window.rendererInterface()->graphicsApi() : QSGRendererInterface::Unknown;
    qInfo("%-18s scene graph API %d, node drawn %d, grab %dx%d at %.1fx", QTest::currentDataTag(), int(api), int(item->drawn), gpu.width(), gpu.height(), gpu.devicePixelRatio());
    if (!item->available)
        skipOrFail("The scene graph here is not RHI-based (software renderer): EditGpuNode is not used.");
    QVERIFY(item->drawn);
    // A display with a scale factor (a Retina Mac): Qt 6.12 renders the unexposed window at 1x into the top left of a
    // scaled image, which cannot be compared pixel for pixel. QT_SCALE_FACTOR=0.5 there gives 1x.
    if (gpu.devicePixelRatio() != 1.0)
        QSKIP("The display is scaled: run with a scale factor of 1 (QT_SCALE_FACTOR) to compare pixels.");
    const QImage cpu = overBlack(EditRenderer::render(input, edit));
    gpu = overBlack(gpu.convertToFormat(QImage::Format_RGBA8888_Premultiplied));
    if (const QString keep = qEnvironmentVariable("NCP_TEST_OUTPUT_DIR"); !keep.isEmpty()) {
        gpu.save(keep + u"/scenegraph-"_s + QString::fromLatin1(QTest::currentDataTag()) + u"-gpu.png"_s);
        cpu.save(keep + u"/scenegraph-"_s + QString::fromLatin1(QTest::currentDataTag()) + u"-cpu.png"_s);
    }
    QCOMPARE(gpu.size(), cpu.size());
    const ImageDifference difference = compareImages(gpu, cpu);
    qInfo("%-18s mean %.3f p99 %.3f max %.3f", QTest::currentDataTag(), difference.mean, difference.p99, difference.max);
    QVERIFY2(difference.mean <= 0.5, qPrintable(QStringLiteral("mean ΔE %1").arg(difference.mean)));
    QVERIFY2(difference.max <= 1.5, qPrintable(QStringLiteral("max ΔE %1").arg(difference.max)));
}

void TestEditGpu::cleanupTestCase()
{
    m_rhi.reset();
    m_surface.reset();
}

QTEST_MAIN(TestEditGpu)
#include "test_editgpu.moc"
