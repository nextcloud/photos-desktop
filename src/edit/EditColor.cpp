// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditColor.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ncp::edit {

namespace {
constexpr double pi = 3.14159265358979323846;

double toLinear(double v)
{
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double labF(double t)
{
    constexpr double delta = 6.0 / 29.0;
    return t > delta * delta * delta ? std::cbrt(t) : t / (3 * delta * delta) + 4.0 / 29.0;
}

double degrees(double radians)
{
    const double d = radians * 180 / pi;
    return d < 0 ? d + 360 : d;
}

/// The Lab of every 8-bit sRGB pixel through a cache of the 256 linear values.
std::vector<Lab> labPixels(const QImage &image)
{
    static const auto linear = [] {
        std::array<double, 256> table{};
        for (int i = 0; i < 256; ++i)
            table[size_t(i)] = toLinear(i / 255.0);
        return table;
    }();
    const QImage rgb = image.convertToFormat(QImage::Format_RGBX8888);
    std::vector<Lab> out(size_t(rgb.width()) * size_t(rgb.height()));
    for (int y = 0; y < rgb.height(); ++y) {
        const uchar *line = rgb.constScanLine(y);
        for (int x = 0; x < rgb.width(); ++x) {
            const double r = linear[line[x * 4]], g = linear[line[x * 4 + 1]], b = linear[line[x * 4 + 2]];
            const double X = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b;
            const double Y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
            const double Z = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b;
            const double fx = labF(X / 0.95047), fy = labF(Y), fz = labF(Z / 1.08883);
            out[size_t(y) * size_t(rgb.width()) + size_t(x)] = {116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)};
        }
    }
    return out;
}
} // namespace

Lab srgbToLab(double r, double g, double b)
{
    const double lr = toLinear(r), lg = toLinear(g), lb = toLinear(b);
    const double X = 0.4124564 * lr + 0.3575761 * lg + 0.1804375 * lb;
    const double Y = 0.2126729 * lr + 0.7151522 * lg + 0.0721750 * lb;
    const double Z = 0.0193339 * lr + 0.1191920 * lg + 0.9503041 * lb;
    const double fx = labF(X / 0.95047), fy = labF(Y), fz = labF(Z / 1.08883);
    return {116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)};
}

double ciede2000(const Lab &first, const Lab &second)
{
    const double l1 = first[0], a1 = first[1], b1 = first[2];
    const double l2 = second[0], a2 = second[1], b2 = second[2];
    const double c1 = std::hypot(a1, b1), c2 = std::hypot(a2, b2);
    const double cMean = (c1 + c2) / 2;
    const double c7 = std::pow(cMean, 7);
    const double g = 0.5 * (1 - std::sqrt(c7 / (c7 + std::pow(25.0, 7))));
    const double a1p = (1 + g) * a1, a2p = (1 + g) * a2;
    const double c1p = std::hypot(a1p, b1), c2p = std::hypot(a2p, b2);
    const double h1p = (a1p == 0 && b1 == 0) ? 0 : degrees(std::atan2(b1, a1p));
    const double h2p = (a2p == 0 && b2 == 0) ? 0 : degrees(std::atan2(b2, a2p));
    const double dL = l2 - l1;
    const double dC = c2p - c1p;
    double dh = 0;
    if (c1p * c2p != 0) {
        dh = h2p - h1p;
        if (dh > 180)
            dh -= 360;
        else if (dh < -180)
            dh += 360;
    }
    const double dH = 2 * std::sqrt(c1p * c2p) * std::sin(dh * pi / 360);
    const double lMean = (l1 + l2) / 2;
    const double cpMean = (c1p + c2p) / 2;
    double hMean = h1p + h2p;
    if (c1p * c2p != 0) {
        if (std::abs(h1p - h2p) <= 180)
            hMean /= 2;
        else
            hMean = h1p + h2p < 360 ? (hMean + 360) / 2 : (hMean - 360) / 2;
    }
    const double t = 1 - 0.17 * std::cos((hMean - 30) * pi / 180) + 0.24 * std::cos(2 * hMean * pi / 180) +
                     0.32 * std::cos((3 * hMean + 6) * pi / 180) - 0.20 * std::cos((4 * hMean - 63) * pi / 180);
    const double dTheta = 30 * std::exp(-std::pow((hMean - 275) / 25, 2));
    const double cp7 = std::pow(cpMean, 7);
    const double rc = 2 * std::sqrt(cp7 / (cp7 + std::pow(25.0, 7)));
    const double sl = 1 + 0.015 * std::pow(lMean - 50, 2) / std::sqrt(20 + std::pow(lMean - 50, 2));
    const double sc = 1 + 0.045 * cpMean;
    const double sh = 1 + 0.015 * cpMean * t;
    const double rt = -std::sin(2 * dTheta * pi / 180) * rc;
    const double tl = dL / sl, tc = dC / sc, th = dH / sh;
    return std::sqrt(tl * tl + tc * tc + th * th + rt * tc * th);
}

ImageDifference compareImages(const QImage &first, const QImage &second)
{
    ImageDifference result;
    if (first.size() != second.size() || first.isNull())
        return {1e9, 1e9, 1e9};
    const auto a = labPixels(first);
    const auto b = labPixels(second);
    std::vector<double> values(a.size());
    double sum = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        values[i] = ciede2000(a[i], b[i]);
        sum += values[i];
        result.max = std::max(result.max, values[i]);
    }
    result.mean = sum / double(values.size());
    const size_t k = std::min(values.size() - 1, size_t(double(values.size()) * 0.99));
    std::nth_element(values.begin(), values.begin() + std::ptrdiff_t(k), values.end());
    result.p99 = values[k];
    return result;
}

QImage differenceMap(const QImage &first, const QImage &second, double scale)
{
    if (first.size() != second.size() || first.isNull())
        return {};
    const auto a = labPixels(first);
    const auto b = labPixels(second);
    QImage map(first.size(), QImage::Format_Grayscale8);
    for (int y = 0; y < map.height(); ++y) {
        uchar *line = map.scanLine(y);
        for (int x = 0; x < map.width(); ++x) {
            const size_t i = size_t(y) * size_t(map.width()) + size_t(x);
            line[x] = uchar(std::clamp(ciede2000(a[i], b[i]) / scale, 0.0, 1.0) * 255 + 0.5);
        }
    }
    return map;
}

} // namespace ncp::edit
