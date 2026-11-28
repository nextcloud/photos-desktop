// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosMedia/FilmExporter.swift, PhotosMedia/FilmLookFilter.swift,
// PhotosAppUI/Discover/MemoryFilmPlayer.swift (title card, flight route and caption).

#include "FilmFrameRenderer.h"

#include <QCoreApplication>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QTextLayout>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;
using namespace ncp::domain;

namespace ncp::media {

QString filmSerifFamily()
{
    static const QString family = [] {
        const QStringList families = QFontDatabase::families();
        for (const QString &candidate : {u"New York"_s, u"Georgia"_s, u"Noto Serif"_s, u"DejaVu Serif"_s, u"Liberation Serif"_s,
                                        u"Cambria"_s, u"Times New Roman"_s}) {
            if (families.contains(candidate))
                return candidate;
        }
        QFont font;
        font.setStyleHint(QFont::Serif);
        font.setFamily(u"serif"_s);
        return QFontInfo(font).family();
    }();
    return family;
}

namespace {

/// Where a window `crop` of a picture lands when it fills a frame of `size`.
QRectF placed(const FilmCrop &crop, const QSizeF &size)
{
    const double width = size.width() / crop.width;
    const double height = size.height() / crop.height;
    return {-crop.x * width, -crop.y * height, width, height};
}

/// Draws `text` centred in `width` at `y` with letter spacing; returns the height used.
double drawLines(QPainter &painter, const QString &text, const QFont &font, double width, double y, int maxLines)
{
    QTextLayout layout(text, font);
    QTextOption option(Qt::AlignHCenter);
    option.setWrapMode(QTextOption::WordWrap);
    layout.setTextOption(option);
    layout.beginLayout();
    double height = 0;
    int lines = 0;
    while (lines < maxLines) {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(width);
        line.setPosition(QPointF(0, height));
        height += line.height();
        ++lines;
    }
    layout.endLayout();
    layout.draw(&painter, QPointF(0, y));
    return height;
}

int lineCount(const QString &text, const QFont &font, double width)
{
    QTextLayout layout(text, font);
    QTextOption option(Qt::AlignHCenter);
    option.setWrapMode(QTextOption::WordWrap);
    layout.setTextOption(option);
    layout.beginLayout();
    int lines = 0;
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        ++lines;
    }
    layout.endLayout();
    return lines;
}

/// A soft black shadow of an image's opaque parts.
QImage shadowOf(const QImage &source, double radius, double opacity)
{
    const int factor = std::max(2, int(radius / 2));
    QImage small(std::max(1, source.width() / factor), std::max(1, source.height() / factor), QImage::Format_ARGB32_Premultiplied);
    small.fill(Qt::transparent);
    {
        QPainter p(&small);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(small.rect(), source);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(small.rect(), QColor(0, 0, 0, int(255 * opacity)));
    }
    // Twice down and up again: smooth enough for a shadow.
    QImage smaller = small.scaled(std::max(1, small.width() / 2), std::max(1, small.height() / 2), Qt::IgnoreAspectRatio,
                                  Qt::SmoothTransformation);
    return smaller.scaled(source.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

} // namespace

FilmFrameRenderer::FilmFrameRenderer(Input input)
    : m_input(std::move(input))
{
}

QString FilmFrameRenderer::flightCaption(const QString &from, const QString &to)
{
    if (!from.isEmpty() && !to.isEmpty() && from != to)
        return QCoreApplication::translate("Film", "%1 to %2", "Memory film: caption of a map flight from one place to another.")
            .arg(from, to);
    if (!to.isEmpty())
        return to;
    if (!from.isEmpty())
        return from;
    return QCoreApplication::translate("Film", "On the way", "Memory film: caption of a map flight between places without names.");
}

QImage FilmFrameRenderer::graded(const QImage &image, const FilmLook &look)
{
    if (image.isNull() || !look.gradesColour())
        return image;
    QImage result = image.convertToFormat(QImage::Format_RGB32);
    const auto m = look.colourMatrix();
    // 256-entry tables per matrix cell: one multiply-free lookup per channel and pixel.
    std::array<std::array<std::array<float, 256>, 3>, 3> table{};
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column) {
            for (int v = 0; v < 256; ++v)
                table[row][column][size_t(v)] = float(m[row][column] * v);
        }
    }
    const std::array<float, 3> bias{float(m[0][3] * 255), float(m[1][3] * 255), float(m[2][3] * 255)};
    for (int y = 0; y < result.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < result.width(); ++x) {
            const QRgb pixel = line[x];
            const auto r = size_t(qRed(pixel));
            const auto g = size_t(qGreen(pixel));
            const auto b = size_t(qBlue(pixel));
            auto channel = [&](size_t row) {
                const float value = table[row][0][r] + table[row][1][g] + table[row][2][b] + bias[row];
                return int(std::clamp(value + 0.5f, 0.0f, 255.0f));
            };
            line[x] = qRgb(channel(0), channel(1), channel(2));
        }
    }
    return result;
}

QImage FilmFrameRenderer::blurred(const QImage &image, int width)
{
    if (image.isNull())
        return {};
    const QImage tiny = image.scaledToWidth(width, Qt::SmoothTransformation);
    return tiny.scaledToWidth(width * 4, Qt::SmoothTransformation);
}

const FilmFrameRenderer::Picture &FilmFrameRenderer::picture(int shot)
{
    auto it = m_pictures.find(shot);
    if (it != m_pictures.end())
        return it.value();
    // Keep only a few pictures around: the film moves forward.
    if (m_pictures.size() > 6) {
        QList<int> keys = m_pictures.keys();
        std::sort(keys.begin(), keys.end());
        for (const int key : keys) {
            if (key < shot - 1 || key > shot + 3)
                m_pictures.remove(key);
        }
    }
    Picture picture;
    if (m_input.picture) {
        QImage source = m_input.picture(shot);
        // Never larger than needed for the frame with the camera's closest window.
        const QSize limit = m_input.size * (m_input.zoom + 0.35);
        if (source.width() > limit.width() * 2 || source.height() > limit.height() * 2)
            source = source.scaled(limit * 2, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        picture.graded = graded(source, m_input.look);
        picture.fill = blurred(picture.graded);
    }
    return m_pictures.insert(shot, picture).value();
}

KenBurns::Motion FilmFrameRenderer::motion(int segment, int shot)
{
    auto it = m_motions.find(segment);
    if (it != m_motions.end())
        return it.value();
    const auto &shots = m_input.plan.shots();
    const double aspect = shot >= 0 && size_t(shot) < shots.size() ? shots[size_t(shot)].aspectRatio : 4.0 / 3;
    const std::optional<FilmCrop> focus = shot >= 0 && size_t(shot) < m_input.focus.size() ? m_input.focus[size_t(shot)] : std::nullopt;
    const bool still = m_input.still || (shot >= 0 && size_t(shot) < shots.size() && shots[size_t(shot)].isVideo());
    const auto result = KenBurns::motion(aspect, double(m_input.size.width()) / m_input.size.height(), focus,
                                         m_input.plan.segments()[size_t(segment)].seed, still, m_input.zoom);
    m_motions.insert(segment, result);
    return result;
}

QImage FilmFrameRenderer::render(double time)
{
    const QSize size = m_input.size;
    QImage frame(size, QImage::Format_RGB32);
    frame.fill(Qt::black);
    {
        QPainter painter(&frame);
        painter.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing | QPainter::TextAntialiasing);
        const auto layers = m_input.plan.layers(time);
        for (const auto &layer : layers) {
            if (layer.opacity >= 0.999) {
                drawLayer(painter, layer, time);
                continue;
            }
            // A cross-fade: the incoming segment is drawn whole into a layer, then faded in over the outgoing one.
            if (m_layer.size() != size)
                m_layer = QImage(size, QImage::Format_RGB32);
            m_layer.fill(Qt::black);
            {
                QPainter layerPainter(&m_layer);
                layerPainter.setRenderHints(painter.renderHints());
                drawLayer(layerPainter, layer, time);
            }
            painter.setOpacity(layer.opacity);
            painter.drawImage(0, 0, m_layer);
            painter.setOpacity(1);
        }
    }
    if (m_input.look.vignette > 0 || m_input.look.isAnimated()) {
        const QImage source = m_input.look.jitter > 0 ? frame.copy() : QImage();
        QPainter painter(&frame);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        if (m_input.look.jitter > 0) {
            // The jittering gate: the frame drawn a little larger and moved.
            const auto offset = m_input.look.jitterOffset(time);
            const double scale = m_input.look.overscan();
            const double w = size.width() * scale;
            const double h = size.height() * scale;
            painter.fillRect(frame.rect(), Qt::black);
            painter.drawImage(QRectF((size.width() - w) / 2 + offset.x * size.height(), (size.height() - h) / 2 + offset.y * size.height(), w, h),
                              source);
        }
        drawLook(painter, time);
    }
    const double brightness = m_input.plan.brightness(time);
    if (brightness < 1) {
        QPainter painter(&frame);
        painter.fillRect(frame.rect(), QColor(0, 0, 0, int(std::round(255 * (1 - brightness)))));
    }
    return frame;
}

void FilmFrameRenderer::drawLayer(QPainter &painter, const FilmLayer &layer, double)
{
    const FilmSegment &segment = m_input.plan.segments()[size_t(layer.segment)];
    switch (segment.kind) {
    case FilmSegment::Kind::Title:
        if (const auto cover = m_input.plan.cover())
            drawShot(painter, *cover, layer.segment, layer, false);
        drawTitle(painter);
        break;
    case FilmSegment::Kind::Shot: drawShot(painter, segment.index, layer.segment, layer, true); break;
    case FilmSegment::Kind::Flight: drawFlight(painter, segment, layer); break;
    case FilmSegment::Kind::Card: {
        const QImage card = m_input.card ? m_input.card(segment.index) : QImage();
        if (!card.isNull()) {
            const QSizeF fitted = QSizeF(card.size()).scaled(QSizeF(m_input.size), Qt::KeepAspectRatio);
            painter.drawImage(QRectF((m_input.size.width() - fitted.width()) / 2, (m_input.size.height() - fitted.height()) / 2,
                                     fitted.width(), fitted.height()),
                              card);
        }
        break;
    }
    }
}

void FilmFrameRenderer::drawShot(QPainter &painter, int shot, int segment, const FilmLayer &layer, bool showsClip)
{
    const Picture &pic = picture(shot);
    const KenBurns::Motion move = motion(segment, shot);
    const FilmCrop crop = move.crop(layer.progress);
    const QSizeF frame(m_input.size);
    if (move.fits && !pic.fill.isNull()) {
        const QSizeF cover = QSizeF(pic.fill.size()).scaled(frame, Qt::KeepAspectRatioByExpanding);
        painter.drawImage(QRectF((frame.width() - cover.width()) / 2, (frame.height() - cover.height()) / 2, cover.width(), cover.height()),
                          pic.fill);
        painter.fillRect(QRectF(QPointF(0, 0), frame), QColor(0, 0, 0, 115));
    }
    const QRectF target = placed(crop, frame);
    if (!pic.graded.isNull())
        painter.drawImage(target, pic.graded);
    if (showsClip && m_input.clipFrame) {
        const auto &shots = m_input.plan.shots();
        const FilmShot &s = shots[size_t(shot)];
        const bool plays = s.kind == FilmShot::Kind::Video || (s.kind == FilmShot::Kind::LivePhoto && layer.elapsed <= s.clip);
        if (plays && layer.elapsed >= 0) {
            const QImage clip = m_input.clipFrame(shot, layer.elapsed);
            if (!clip.isNull())
                painter.drawImage(target, graded(clip, m_input.look));
        }
    }
}

void FilmFrameRenderer::drawFlight(QPainter &painter, const FilmSegment &segment, const FilmLayer &layer)
{
    const QSize size = m_input.size;
    const double aspect = double(size.width()) / size.height();
    const auto region = MapFlight::region(segment.from, segment.to, aspect);
    const FilmPoint from = MapFlight::place(segment.from, region);
    const FilmPoint to = MapFlight::place(segment.to, region);
    QImage &map = m_maps[layer.segment];
    if (map.isNull()) {
        // Without a map service: a night-blue background with a faint grid, the stops placed where they are in the region.
        map = QImage(size, QImage::Format_RGB32);
        QPainter p(&map);
        QLinearGradient gradient(0, size.height(), 0, 0);
        gradient.setColorAt(0, QColor::fromRgbF(0.04f, 0.1f, 0.2f));
        gradient.setColorAt(1, QColor::fromRgbF(0.01f, 0.03f, 0.07f));
        p.fillRect(map.rect(), gradient);
        p.setPen(QPen(QColor(255, 255, 255, 18), 1));
        for (int step = 1; step < 12; ++step) {
            const double x = size.width() * step / 12.0;
            const double y = size.height() * step / 12.0;
            p.drawLine(QPointF(x, 0), QPointF(x, size.height()));
            p.drawLine(QPointF(0, y), QPointF(size.width(), y));
        }
    }
    const FilmCrop crop = MapFlight::camera(layer.progress, from, to, m_input.still);
    painter.drawImage(placed(crop, QSizeF(size)), map);
    auto point = [&](FilmPoint p) {
        return QPointF((p.x - crop.x) / crop.width * size.width(), (p.y - crop.y) / crop.height * size.height());
    };
    const double travelled = MapFlight::travelled(layer.progress);
    QPainterPath route(point(from));
    for (int step = 1; step <= 48; ++step)
        route.lineTo(point(MapFlight::point(double(step) / 48 * travelled, from, to)));
    const double line = std::max(3.0, size.height() / 160.0);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 90), line * 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(route);
    painter.setPen(QPen(Qt::white, line, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(route);
    painter.setPen(Qt::NoPen);
    for (const FilmPoint stop : {from, to}) {
        painter.setBrush(Qt::white);
        painter.drawEllipse(point(stop), line * 2.2, line * 2.2);
        painter.setBrush(QColor::fromRgbF(0, 0.51f, 0.79f));
        painter.drawEllipse(point(stop), line * 1.3, line * 1.3);
    }
    painter.setBrush(Qt::white);
    painter.drawEllipse(point(MapFlight::point(travelled, from, to)), line * 1.6, line * 1.6);
    drawCaption(painter, flightCaption(segment.fromName, segment.toName));
}

const QImage &FilmFrameRenderer::titleOverlay()
{
    if (!m_titleOverlay.isNull())
        return m_titleOverlay;
    const QSize size = m_input.size;
    // The text is sized to the frame's height, but no more than a narrow (portrait) frame's width allows.
    const double h = std::min(double(size.height()), size.width() * 1.25);
    const double width = size.width() - 2 * h * 0.08;
    QImage text(size, QImage::Format_ARGB32_Premultiplied);
    text.fill(Qt::transparent);

    QFont titleFont(filmSerifFamily());
    titleFont.setWeight(QFont::Bold);
    double titleSize = h * 0.075;
    titleFont.setPixelSize(int(titleSize));
    // Two lines at most; smaller (down to half) when the title is long.
    while (lineCount(m_input.title, titleFont, width) > 2 && titleSize > h * 0.075 * 0.5) {
        titleSize *= 0.92;
        titleFont.setPixelSize(int(titleSize));
    }
    QFont subtitleFont;
    subtitleFont.setPixelSize(int(h * 0.026));
    subtitleFont.setWeight(QFont::DemiBold);
    subtitleFont.setLetterSpacing(QFont::AbsoluteSpacing, h * 0.004);
    QFont placeFont(filmSerifFamily());
    placeFont.setPixelSize(int(h * 0.03));
    placeFont.setItalic(true);

    const QString subtitle = m_input.subtitle.toUpper();
    const bool showsPlace = !m_input.place.isEmpty() && m_input.place != m_input.title;
    const double spacing = h * 0.012;
    const double titleHeight = std::min(lineCount(m_input.title, titleFont, width), 2) * QFontMetricsF(titleFont).height();
    const double subtitleHeight = subtitle.isEmpty() ? 0 : QFontMetricsF(subtitleFont).height();
    const double placeHeight = showsPlace ? QFontMetricsF(placeFont).height() : 0;
    const double total = titleHeight + (subtitleHeight > 0 ? spacing + subtitleHeight : 0) + (placeHeight > 0 ? spacing + placeHeight : 0);
    {
        QPainter p(&text);
        p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
        p.setPen(Qt::white);
        p.translate(h * 0.08, 0);
        double y = (size.height() - total) / 2;
        y += drawLines(p, m_input.title, titleFont, width, y, 2);
        if (!subtitle.isEmpty())
            y += spacing + drawLines(p, subtitle, subtitleFont, width, y + spacing, 1);
        if (showsPlace)
            drawLines(p, m_input.place, placeFont, width, y + spacing, 1);
    }
    m_titleOverlay = QImage(size, QImage::Format_ARGB32_Premultiplied);
    m_titleOverlay.fill(Qt::transparent);
    QPainter p(&m_titleOverlay);
    QRadialGradient gradient(QPointF(size.width() / 2.0, size.height() / 2.0), h * 0.8);
    gradient.setColorAt(0, QColor(0, 0, 0, 115));
    gradient.setColorAt(1, QColor(0, 0, 0, 0));
    p.fillRect(m_titleOverlay.rect(), gradient);
    p.drawImage(0, 0, shadowOf(text, h * 0.02, 0.65));
    p.drawImage(0, 0, text);
    return m_titleOverlay;
}

void FilmFrameRenderer::drawTitle(QPainter &painter)
{
    painter.drawImage(0, 0, titleOverlay());
}

void FilmFrameRenderer::drawCaption(QPainter &painter, const QString &text)
{
    const QSize size = m_input.size;
    const double h = std::min(double(size.height()), size.width() * 1.25);
    QFont font(filmSerifFamily());
    font.setPixelSize(int(h * 0.04));
    font.setWeight(QFont::DemiBold);
    const QFontMetricsF metrics(font);
    const QRectF box(0, size.height() - h * 0.12 - metrics.height(), size.width(), metrics.height());
    painter.setFont(font);
    painter.setPen(QColor(0, 0, 0, 150));
    painter.drawText(box.translated(0, h * 0.004), Qt::AlignCenter, text);
    painter.setPen(Qt::white);
    painter.drawText(box, Qt::AlignCenter, text);
}

const QImage &FilmFrameRenderer::vignette()
{
    if (!m_vignette.isNull())
        return m_vignette;
    const QSize size = m_input.size;
    m_vignette = QImage(size, QImage::Format_ARGB32_Premultiplied);
    m_vignette.fill(Qt::transparent);
    // Clear in the middle, `vignette × 0.85` black at the corners (FilmLookFilter's radii).
    const double half = std::hypot(size.width(), size.height()) / 2;
    const double inner = half * 0.45;
    const double outer = half * 1.05;
    QRadialGradient gradient(QPointF(size.width() / 2.0, size.height() / 2.0), outer);
    gradient.setColorAt(inner / outer, QColor(0, 0, 0, 0));
    gradient.setColorAt(1, QColor(0, 0, 0, int(255 * std::min(1.0, m_input.look.vignette * 0.85))));
    QPainter p(&m_vignette);
    p.fillRect(m_vignette.rect(), gradient);
    return m_vignette;
}

const QImage &FilmFrameRenderer::grainTile()
{
    if (!m_grain.isNull())
        return m_grain;
    // Mid-grey noise whose strength is the look's grain; soft-light blended (grey: no change).
    constexpr int side = 256;
    const double strength = std::min(1.0, m_input.look.grain * 0.55);
    QImage tile(side, side, QImage::Format_RGB32);
    std::uint64_t seed = 1;
    for (int y = 0; y < side; ++y) {
        auto *line = reinterpret_cast<QRgb *>(tile.scanLine(y));
        for (int x = 0; x < side; ++x) {
            const double value = 0.5 - strength / 2 + strength * FilmLook::noise(seed++);
            const int grey = int(std::round(value * 255));
            line[x] = qRgb(grey, grey, grey);
        }
    }
    // Grain is about two pixels big in a 1080p video.
    const double pixel = std::max(0.5, m_input.size.height() / 540.0);
    m_grain = tile.scaled(int(side * pixel), int(side * pixel), Qt::IgnoreAspectRatio, Qt::FastTransformation);
    return m_grain;
}

void FilmFrameRenderer::drawLook(QPainter &painter, double time)
{
    const FilmLook &look = m_input.look;
    const QRect bounds(QPoint(0, 0), m_input.size);
    const double light = look.light(time);
    if (light < 1)
        painter.fillRect(bounds, QColor(0, 0, 0, int(std::round(255 * (1 - light)))));
    if (look.vignette > 0)
        painter.drawImage(0, 0, vignette());
    if (look.grain > 0) {
        const QImage &tile = grainTile();
        const auto offset = look.grainOffset(time);
        painter.setCompositionMode(QPainter::CompositionMode_SoftLight);
        const QPointF start(-offset.x * tile.width(), -offset.y * tile.height());
        for (double y = start.y(); y < bounds.height(); y += tile.height()) {
            for (double x = start.x(); x < bounds.width(); x += tile.width())
                painter.drawImage(QPointF(x, y), tile);
        }
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    }
}

} // namespace ncp::media
