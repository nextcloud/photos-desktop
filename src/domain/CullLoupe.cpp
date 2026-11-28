// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/LoupeAnalysis.swift.

#include "CullLoupe.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ncp::domain {

CullPixels::CullPixels(int w, int h, QByteArray data)
    : width(w)
    , height(h)
    , bytes(std::move(data))
{
}

CullPixels CullPixels::filled(int w, int h, uint8_t r, uint8_t g, uint8_t b)
{
    QByteArray data(qsizetype(w) * h * 4, char(-1)); // 0xff
    auto *p = reinterpret_cast<uint8_t *>(data.data());
    for (qsizetype i = 0; i < data.size(); i += 4) {
        p[i] = r;
        p[i + 1] = g;
        p[i + 2] = b;
    }
    return CullPixels(w, h, data);
}

int CullHistogram::scale() const
{
    int best = 0;
    for (const auto *channel : {&red, &green, &blue, &luminance})
        best = std::max(best, *std::max_element(channel->begin() + 1, channel->end() - 1));
    return std::max(best, 1);
}

CullHints::Focus CullHints::focus() const
{
    if (!measured)
        return Focus::Unknown;
    if (sharpness < CullLoupe::softBelow)
        return Focus::Soft;
    if (sharpness < CullLoupe::sharpFrom)
        return Focus::Fair;
    return Focus::Sharp;
}

CullHints::Exposure CullHints::exposure() const
{
    if (clippedHighlights > CullLoupe::clippingWarning)
        return Exposure::HighlightsClipped;
    if (clippedShadows > CullLoupe::clippingWarning)
        return Exposure::ShadowsClipped;
    if (meanLuma < 50)
        return Exposure::Dark;
    if (meanLuma > 205)
        return Exposure::Bright;
    return Exposure::Fine;
}

namespace CullLoupe {

CullHistogram histogram(const CullPixels &image)
{
    CullHistogram result;
    if (!image.isValid())
        return result;
    const uint8_t *p = image.data();
    const qsizetype count = image.bytes.size();
    for (qsizetype i = 0; i < count; i += 4) {
        const int r = p[i], g = p[i + 1], b = p[i + 2];
        ++result.red[size_t(r)];
        ++result.green[size_t(g)];
        ++result.blue[size_t(b)];
        ++result.luminance[size_t(std::min(luma(r, g, b), 255))];
    }
    return result;
}

CullOverlay clipping(const CullPixels &image)
{
    CullOverlay result;
    if (!image.isValid())
        return result;
    QByteArray output(image.bytes.size(), char(0));
    auto *out = reinterpret_cast<uint8_t *>(output.data());
    const uint8_t *p = image.data();
    qsizetype marked = 0;
    for (qsizetype i = 0; i < image.bytes.size(); i += 4) {
        const uint8_t r = p[i], g = p[i + 1], b = p[i + 2];
        if (r >= highlightLimit || g >= highlightLimit || b >= highlightLimit) {
            out[i] = 255;
            out[i + 1] = 0;
            out[i + 2] = 0;
            out[i + 3] = 255;
            ++marked;
        } else if (r <= shadowLimit && g <= shadowLimit && b <= shadowLimit) {
            out[i] = 0;
            out[i + 1] = 90;
            out[i + 2] = 255;
            out[i + 3] = 255;
            ++marked;
        }
    }
    result.pixels = CullPixels(image.width, image.height, output);
    result.coverage = double(marked) / double(std::max(1, image.width * image.height));
    return result;
}

static std::vector<int16_t> lumaPlane(const CullPixels &image)
{
    std::vector<int16_t> plane(size_t(image.width) * size_t(image.height));
    const uint8_t *p = image.data();
    for (size_t pixel = 0; pixel < plane.size(); ++pixel) {
        const size_t i = pixel * 4;
        plane[pixel] = int16_t(luma(p[i], p[i + 1], p[i + 2]));
    }
    return plane;
}

CullOverlay focusPeaking(const CullPixels &image, uint8_t cr, uint8_t cg, uint8_t cb)
{
    CullOverlay result;
    if (!image.isValid())
        return result;
    const int width = image.width;
    const int height = image.height;
    QByteArray output(image.bytes.size(), char(0));
    if (width < 3 || height < 3) {
        result.pixels = CullPixels(width, height, output);
        return result;
    }
    const auto plane = lumaPlane(image);
    std::vector<uint16_t> magnitude(plane.size(), 0);
    std::vector<int> counts(2041, 0);
    for (int y = 1; y < height - 1; ++y) {
        const size_t above = size_t(y - 1) * size_t(width);
        const size_t row = size_t(y) * size_t(width);
        const size_t below = size_t(y + 1) * size_t(width);
        for (int x = 1; x < width - 1; ++x) {
            const int a = plane[above + size_t(x) - 1], b = plane[above + size_t(x)], c = plane[above + size_t(x) + 1];
            const int d = plane[row + size_t(x) - 1], f = plane[row + size_t(x) + 1];
            const int g = plane[below + size_t(x) - 1], h = plane[below + size_t(x)], i = plane[below + size_t(x) + 1];
            const int gx = (c + 2 * f + i) - (a + 2 * d + g);
            const int gy = (g + 2 * h + i) - (a + 2 * b + c);
            const int value = std::min(std::abs(gx) + std::abs(gy), 2040);
            magnitude[row + size_t(x)] = uint16_t(value);
            ++counts[size_t(value)];
        }
    }
    // The threshold: the strength above which the sharpest share lies, at least the floor.
    const auto allowed = qint64(double(width) * double(height) * peakingShare);
    int threshold = 2040;
    qint64 aboveCount = 0;
    while (threshold > peakingFloor) {
        aboveCount += counts[size_t(threshold)];
        if (aboveCount > allowed)
            break;
        --threshold;
    }
    threshold = std::max(threshold + 1, peakingFloor);
    auto *out = reinterpret_cast<uint8_t *>(output.data());
    qsizetype marked = 0;
    for (size_t pixel = 0; pixel < magnitude.size(); ++pixel) {
        if (int(magnitude[pixel]) < threshold)
            continue;
        const size_t i = pixel * 4;
        out[i] = cr;
        out[i + 1] = cg;
        out[i + 2] = cb;
        out[i + 3] = 255;
        ++marked;
    }
    result.pixels = CullPixels(width, height, output);
    result.coverage = double(marked) / double(width * height);
    return result;
}

double laplacianVariance(const CullPixels &image)
{
    if (!image.isValid() || image.width < 3 || image.height < 3)
        return 0;
    const int width = image.width;
    const int height = image.height;
    const auto plane = lumaPlane(image);
    double sum = 0;
    double squares = 0;
    qint64 n = 0;
    for (int y = 1; y < height - 1; ++y) {
        const size_t row = size_t(y) * size_t(width);
        for (int x = 1; x < width - 1; ++x) {
            const size_t c = row + size_t(x);
            const int value = plane[c - size_t(width)] + plane[c + size_t(width)] + plane[c - 1] + plane[c + 1] - 4 * plane[c];
            sum += value;
            squares += double(value) * value;
            ++n;
        }
    }
    if (n == 0)
        return 0;
    const double mean = sum / double(n);
    return std::max(0.0, squares / double(n) - mean * mean);
}

CullHints hints(const CullPixels &image)
{
    CullHints result;
    if (!image.isValid())
        return result;
    const uint8_t *p = image.data();
    qint64 highlights = 0, shadows = 0;
    double lumaSum = 0;
    for (qsizetype i = 0; i < image.bytes.size(); i += 4) {
        const uint8_t r = p[i], g = p[i + 1], b = p[i + 2];
        if (r >= highlightLimit || g >= highlightLimit || b >= highlightLimit)
            ++highlights;
        else if (r <= shadowLimit && g <= shadowLimit && b <= shadowLimit)
            ++shadows;
        lumaSum += luma(r, g, b);
    }
    const double total = double(std::max(1, image.width * image.height));
    result.clippedHighlights = double(highlights) / total;
    result.clippedShadows = double(shadows) / total;
    result.meanLuma = lumaSum / total;
    result.sharpness = laplacianVariance(image);
    result.measured = true;
    return result;
}

} // namespace CullLoupe

namespace CullGeometry {

double fitScale(const QSizeF &pixels, const QSizeF &area)
{
    if (pixels.width() <= 0 || pixels.height() <= 0 || area.width() <= 0 || area.height() <= 0)
        return 1;
    return std::min(area.width() / pixels.width(), area.height() / pixels.height());
}

double actualPixelsZoom(const QSizeF &pixels, const QSizeF &area, double devicePixelRatio)
{
    const double fit = fitScale(pixels, area);
    if (fit <= 0 || devicePixelRatio <= 0)
        return 1;
    return std::max(1.0, 1.0 / (devicePixelRatio * fit));
}

double loupeZoom(const QSizeF &pixels, const QSizeF &area, double devicePixelRatio)
{
    return std::max(2.0, actualPixelsZoom(pixels, area, devicePixelRatio));
}

QPointF photoPoint(const QPointF &location, const QSizeF &pixels, const QSizeF &area)
{
    const double fit = fitScale(pixels, area);
    const QSizeF shown(pixels.width() * fit, pixels.height() * fit);
    if (shown.width() <= 0 || shown.height() <= 0)
        return {0.5, 0.5};
    const QPointF origin((area.width() - shown.width()) / 2, (area.height() - shown.height()) / 2);
    const double x = (location.x() - origin.x()) / shown.width();
    const double y = (location.y() - origin.y()) / shown.height();
    return {std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)};
}

QPointF clampedCenter(const QPointF &center, const QSizeF &shown, const QSizeF &area)
{
    auto clamp = [](double value, double shownLength, double areaLength) {
        if (shownLength <= areaLength || shownLength <= 0)
            return 0.5;
        const double half = areaLength / 2 / shownLength;
        return std::clamp(value, half, 1 - half);
    };
    return {clamp(center.x(), shown.width(), area.width()), clamp(center.y(), shown.height(), area.height())};
}

} // namespace CullGeometry

} // namespace ncp::domain
