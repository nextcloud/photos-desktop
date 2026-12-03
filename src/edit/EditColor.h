// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Colour differences for comparing renders (SPEC §7.15): CIE L*a*b* (D65) of sRGB pixels and the CIEDE2000 difference,
// per image as mean, 99th percentile and maximum. Used by the golden-render and GPU/CPU tests.

#pragma once

#include <QImage>

#include <array>

namespace ncp::edit {

using Lab = std::array<double, 3>;

/// An 8-bit-scale sRGB colour (components 0…1) in CIE L*a*b* with the D65 white.
Lab srgbToLab(double r, double g, double b);
/// CIEDE2000 (Sharma, Wu, Dalal 2005), kL = kC = kH = 1.
double ciede2000(const Lab &first, const Lab &second);

struct ImageDifference
{
    double mean = 0;
    double p99 = 0;
    double max = 0;
};

/// ΔE2000 per pixel of two pictures of the same size (alpha ignored).
ImageDifference compareImages(const QImage &first, const QImage &second);
/// A grey map of the differences: black = equal, white = `scale` or more.
QImage differenceMap(const QImage &first, const QImage &second, double scale);

} // namespace ncp::edit
