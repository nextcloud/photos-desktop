// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The loupe's analysis (SPEC-2026-11-27 §7.1 row §16.5; Apple §16.5.2): histogram, clipping warnings, focus peaking,
// and the sharpness and exposure hints of the culling view — plain arithmetic on the CPU from a preview's pixels, no
// GPU and no machine learning (SPEC-2026-11-27 §9: "classic, non-learning image processing is fine"). Also the loupe's
// geometry (100 %). Pure. Ported from photos-apple: PhotosDomain/LoupeAnalysis.swift; the Laplacian sharpness is this
// app's own.

#pragma once

#include <QByteArray>
#include <QPointF>
#include <QSizeF>
#include <QString>

#include <array>
#include <cstdint>
#include <vector>

namespace ncp::domain {

/// 8-bit RGBA pixels, row after row (`width * 4` bytes per row). Alpha is ignored.
struct CullPixels
{
    int width = 0;
    int height = 0;
    QByteArray bytes;

    CullPixels() = default;
    CullPixels(int w, int h, QByteArray data);
    /// A picture of one colour (tests, placeholders).
    static CullPixels filled(int w, int h, uint8_t r, uint8_t g, uint8_t b);
    bool isValid() const { return width > 0 && height > 0 && bytes.size() == qsizetype(width) * height * 4; }
    const uint8_t *data() const { return reinterpret_cast<const uint8_t *>(bytes.constData()); }
};

/// 256 counts per channel and for the luminance.
struct CullHistogram
{
    std::array<int, 256> red{}, green{}, blue{}, luminance{};
    /// The highest count without the ends (pure black and white): one clipped sky otherwise flattens everything else.
    int scale() const;
};

/// What the loupe draws over a photo (RGBA, transparent where nothing is marked) and how much of it is marked.
struct CullOverlay
{
    CullPixels pixels;
    double coverage = 0;
};

/// The culling view's hints about a shot.
struct CullHints
{
    /// Variance of the Laplacian of the luma (higher is sharper), measured at the analysis size.
    double sharpness = 0;
    /// Share of pixels with a channel at the top (254+) / all channels at the bottom (1 or less).
    double clippedHighlights = 0;
    double clippedShadows = 0;
    /// Mean luma, 0–255.
    double meanLuma = 0;
    /// Set by `CullLoupe::hints` (default hints know nothing).
    bool measured = false;

    enum class Focus { Unknown, Soft, Fair, Sharp };
    Focus focus() const;
    enum class Exposure { Fine, Dark, Bright, HighlightsClipped, ShadowsClipped };
    Exposure exposure() const;
};

namespace CullLoupe {

/// Rec. 709 luma in 1/1024 (integer arithmetic).
inline int luma(int r, int g, int b)
{
    return (r * 218 + g * 732 + b * 74) >> 10;
}

inline constexpr uint8_t highlightLimit = 254;
inline constexpr uint8_t shadowLimit = 1;
/// The gradient strength below which nothing is marked, whatever the photo (a soft photo shows no peaking at all).
inline constexpr int peakingFloor = 120;
/// The share of a photo's pixels at most marked: the sharpest edges, not every texture.
inline constexpr double peakingShare = 0.06;
/// Sharpness hints: Laplacian variance at the analysis size (`analysisSize`) below `softBelow` is soft, from
/// `sharpFrom` sharp. Rules of thumb for 8-bit luma at about 1000 px (the classic "variance of Laplacian" blur test).
inline constexpr double softBelow = 60;
inline constexpr double sharpFrom = 180;
/// Longest side the hints are measured at, so the numbers compare across photos of different sizes.
inline constexpr int analysisSize = 1024;
/// A share of clipped pixels above this is worth a warning.
inline constexpr double clippingWarning = 0.02;

CullHistogram histogram(const CullPixels &image);
/// Red over clipped highlights (any channel at 254+), blue over clipped shadows (all at 1 or less).
CullOverlay clipping(const CullPixels &image);
/// The sharpest edges (Sobel gradient of the luma) in magenta: the photo's sharpest `peakingShare`, never below
/// `peakingFloor`.
CullOverlay focusPeaking(const CullPixels &image, uint8_t r = 255, uint8_t g = 40, uint8_t b = 200);
/// Variance of the 4-neighbour Laplacian of the luma (borders left out).
double laplacianVariance(const CullPixels &image);
/// Sharpness, clipping and brightness in one pass over `image` (best at `analysisSize`).
CullHints hints(const CullPixels &image);

} // namespace CullLoupe

namespace CullGeometry {

/// The scale at which a picture of `pixels` fits in `area` (points per pixel).
double fitScale(const QSizeF &pixels, const QSizeF &area);
/// The zoom (relative to "fit") at which one pixel of the photo is one pixel of the screen; never below 1 (a photo
/// smaller than the area is shown whole).
double actualPixelsZoom(const QSizeF &pixels, const QSizeF &area, double devicePixelRatio);
/// The loupe's 100 %: `actualPixelsZoom`, but at least twice "fit" (Apple §16.5.2: a photo with about as many pixels as
/// the screen would otherwise not change).
double loupeZoom(const QSizeF &pixels, const QSizeF &area, double devicePixelRatio);
/// The point of the photo (fractions) under `location` in the area, with the photo fitted and centred; clamped.
QPointF photoPoint(const QPointF &location, const QSizeF &pixels, const QSizeF &area);
/// The centre (fractions of the picture) kept so that the zoomed picture covers its area wherever it can.
QPointF clampedCenter(const QPointF &center, const QSizeF &shown, const QSizeF &area);

} // namespace CullGeometry

} // namespace ncp::domain
