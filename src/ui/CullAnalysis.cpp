// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CullAnalysis.h"

#include "core/InsightsService.h"
#include "core/SimilarService.h"
#include "media/ImagePipeline.h"

#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>
#include <numeric>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
QImage toImage(const domain::CullPixels &pixels)
{
    if (!pixels.isValid())
        return {};
    QImage image(pixels.width, pixels.height, QImage::Format_RGBA8888);
    const qsizetype row = qsizetype(pixels.width) * 4;
    for (int y = 0; y < pixels.height; ++y)
        memcpy(image.scanLine(y), pixels.bytes.constData() + y * row, size_t(row));
    return image;
}

struct Analysed
{
    domain::CullHints hints;
    domain::CullHistogram histogram;
    QImage peaking, clipping;
    double peakingCoverage = 0, clippingCoverage = 0;
};
} // namespace

CullAnalysis::CullAnalysis(QObject *parent)
    : QObject(parent)
{
}

void CullAnalysis::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    disconnect(m_facts);
    if (auto *insights = core::InsightsService::of(session)) {
        m_facts = connect(insights, &core::InsightsService::factsChanged, this, [this](FileId fileId) {
            if (fileId == m_fileId)
                updateExposureLine();
        });
    }
    Q_EMIT sessionChanged();
    start();
}

void CullAnalysis::setFileId(qint64 fileId)
{
    if (m_fileId == fileId)
        return;
    m_fileId = fileId;
    Q_EMIT fileIdChanged();
    start();
}

void CullAnalysis::start()
{
    ++m_generation;
    m_ready = false;
    m_hints = {};
    m_histogram = {};
    m_peaking = m_clipping = QImage();
    m_peakingCoverage = m_clippingCoverage = 0;
    Q_EMIT changed();
    updateExposureLine();
    disconnect(m_loaded);
    if (!m_session || m_fileId <= 0)
        return;
    const auto item = m_session->store().anyItem(m_fileId);
    if (!item || item->kind != MediaKind::Image)
        return;
    auto *pipeline = m_session->pipeline();
    media::ImageKey key;
    key.fileId = m_fileId;
    key.etag = item->etag;
    key.bucket = 1024;
    key.mimeType = item->mimeType;
    key.hasPreview = item->hasPreview;
    key.edit = pipeline->renditionTag(m_fileId);
    if (item->isCollectionChild())
        key.path = item->path;
    m_cacheKey = key.cacheKey();
    const QImage cached = pipeline->cached(key);
    if (!cached.isNull()) {
        compute(cached);
        return;
    }
    m_loaded = connect(pipeline, &media::ImagePipeline::loaded, this, [this, pipeline, key](const QString &cacheKey) {
        if (cacheKey != m_cacheKey)
            return;
        disconnect(m_loaded);
        compute(pipeline->cached(key));
    });
    pipeline->request(key, 3);
}

void CullAnalysis::compute(const QImage &image)
{
    if (image.isNull())
        return;
    const quint64 generation = m_generation;
    QtConcurrent::run([image]() -> Analysed {
        // The hints at a fixed size, so the numbers compare across photos.
        const QImage sized = std::max(image.width(), image.height()) > domain::CullLoupe::analysisSize
                                 ? image.scaled(domain::CullLoupe::analysisSize, domain::CullLoupe::analysisSize, Qt::KeepAspectRatio,
                                                Qt::SmoothTransformation)
                                 : image;
        const auto pixels = core::SimilarService::pixels(sized);
        Analysed result;
        result.hints = domain::CullLoupe::hints(pixels);
        result.histogram = domain::CullLoupe::histogram(pixels);
        const auto peaking = domain::CullLoupe::focusPeaking(pixels);
        const auto clipping = domain::CullLoupe::clipping(pixels);
        result.peaking = toImage(peaking.pixels);
        result.clipping = toImage(clipping.pixels);
        result.peakingCoverage = peaking.coverage;
        result.clippingCoverage = clipping.coverage;
        return result;
    }).then(this, [this, generation](const Analysed &result) {
        if (generation != m_generation)
            return;
        m_hints = result.hints;
        m_histogram = result.histogram;
        m_peaking = result.peaking;
        m_clipping = result.clipping;
        m_peakingCoverage = result.peakingCoverage;
        m_clippingCoverage = result.clippingCoverage;
        m_ready = true;
        Q_EMIT changed();
    });
}

void CullAnalysis::updateExposureLine()
{
    QString line;
    if (auto *insights = core::InsightsService::of(m_session))
        line = insights->exposureLine(m_fileId);
    if (line != m_exposureLine) {
        m_exposureLine = line;
        Q_EMIT exposureLineChanged();
    }
}

QString CullAnalysis::focus() const
{
    switch (m_hints.focus()) {
    case domain::CullHints::Focus::Sharp:
        return u"sharp"_s;
    case domain::CullHints::Focus::Fair:
        return u"fair"_s;
    case domain::CullHints::Focus::Soft:
        return u"soft"_s;
    case domain::CullHints::Focus::Unknown:
        break;
    }
    return {};
}

QString CullAnalysis::focusText() const
{
    switch (m_hints.focus()) {
    case domain::CullHints::Focus::Sharp:
        return tr("Sharp");
    case domain::CullHints::Focus::Fair:
        return tr("Fairly sharp");
    case domain::CullHints::Focus::Soft:
        return tr("Looks soft");
    case domain::CullHints::Focus::Unknown:
        break;
    }
    return {};
}

bool CullAnalysis::exposureWarning() const
{
    return m_ready && m_hints.exposure() != domain::CullHints::Exposure::Fine;
}

QString CullAnalysis::exposureText() const
{
    if (!m_ready)
        return {};
    auto percent = [](double share) { return QString::number(std::max(1, int(std::lround(share * 100)))); };
    switch (m_hints.exposure()) {
    case domain::CullHints::Exposure::HighlightsClipped:
        return tr("Highlights clipped (%1 %)").arg(percent(m_hints.clippedHighlights));
    case domain::CullHints::Exposure::ShadowsClipped:
        return tr("Shadows clipped (%1 %)").arg(percent(m_hints.clippedShadows));
    case domain::CullHints::Exposure::Dark:
        return tr("Dark");
    case domain::CullHints::Exposure::Bright:
        return tr("Bright");
    case domain::CullHints::Exposure::Fine:
        break;
    }
    return tr("Exposure fine");
}

// MARK: - Overlay

CullOverlayItem::CullOverlayItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
}

void CullOverlayItem::setAnalysis(CullAnalysis *analysis)
{
    if (m_analysis == analysis)
        return;
    if (m_analysis)
        disconnect(m_analysis, nullptr, this, nullptr);
    m_analysis = analysis;
    if (m_analysis)
        connect(m_analysis, &CullAnalysis::changed, this, [this] { update(); });
    Q_EMIT analysisChanged();
    update();
}

void CullOverlayItem::setMode(const QString &mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    Q_EMIT modeChanged();
    update();
}

void CullOverlayItem::paint(QPainter *painter)
{
    if (!m_analysis)
        return;
    const QImage image = m_analysis->overlay(m_mode);
    if (image.isNull())
        return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter->drawImage(boundingRect(), image);
}

// MARK: - Histogram

CullHistogramItem::CullHistogramItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
}

void CullHistogramItem::setAnalysis(CullAnalysis *analysis)
{
    if (m_analysis == analysis)
        return;
    if (m_analysis)
        disconnect(m_analysis, nullptr, this, nullptr);
    m_analysis = analysis;
    if (m_analysis)
        connect(m_analysis, &CullAnalysis::changed, this, [this] { update(); });
    Q_EMIT analysisChanged();
    update();
}

void CullHistogramItem::paint(QPainter *painter)
{
    if (!m_analysis || !m_analysis->ready())
        return;
    painter->setRenderHint(QPainter::Antialiasing);
    const auto &h = m_analysis->histogram();
    const double scale = h.scale();
    const QRectF area = boundingRect().adjusted(0, 0, 0, -6);
    auto curve = [&](const std::array<int, 256> &counts, const QColor &color) {
        QPainterPath path;
        path.moveTo(area.left(), area.bottom());
        for (int i = 0; i < 256; ++i) {
            const double x = area.left() + area.width() * i / 255.0;
            const double y = area.bottom() - area.height() * std::min(1.0, counts[size_t(i)] / scale);
            path.lineTo(x, y);
        }
        path.lineTo(area.right(), area.bottom());
        path.closeSubpath();
        painter->fillPath(path, color);
    };
    painter->setCompositionMode(QPainter::CompositionMode_Plus);
    curve(h.red, QColor(220, 40, 40, 150));
    curve(h.green, QColor(40, 200, 40, 150));
    curve(h.blue, QColor(40, 90, 230, 150));
    painter->setCompositionMode(QPainter::CompositionMode_SourceOver);
    curve(h.luminance, QColor(255, 255, 255, 70));
    // Clipping triangles: lit when the ends hold more than 1 % of the photo.
    const qint64 total = std::accumulate(h.luminance.begin(), h.luminance.end(), qint64(0));
    auto triangle = [&](bool left, bool lit, const QColor &color) {
        QPainterPath path;
        const double x = left ? area.left() : area.right();
        const double d = left ? 6 : -6;
        path.moveTo(x, boundingRect().bottom());
        path.lineTo(x + d, boundingRect().bottom());
        path.lineTo(x, boundingRect().bottom() - 6);
        path.closeSubpath();
        painter->fillPath(path, lit ? color : QColor(255, 255, 255, 60));
    };
    const bool shadows = total > 0 && h.luminance[0] + h.luminance[1] > total / 100;
    const bool highlights = total > 0 && (h.red[255] + h.red[254] > total / 100 || h.green[255] + h.green[254] > total / 100
                                          || h.blue[255] + h.blue[254] > total / 100);
    triangle(true, shadows, QColor(0, 90, 255));
    triangle(false, highlights, QColor(255, 40, 40));
}

} // namespace ncp::ui
