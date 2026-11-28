// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/PhotoPalette.swift.

#include "AmbientPalette.h"

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {
double clamp01(double value)
{
    return std::isfinite(value) ? std::min(1.0, std::max(0.0, value)) : 0.0;
}
} // namespace

PaletteColor::PaletteColor(double r, double g, double b)
    : red(clamp01(r))
    , green(clamp01(g))
    , blue(clamp01(b))
{
}

double PaletteColor::relativeLuminance() const
{
    const auto linear = [](double channel) { return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear(red) + 0.7152 * linear(green) + 0.0722 * linear(blue);
}

double PaletteColor::contrast(const PaletteColor &other) const
{
    const double a = relativeLuminance();
    const double b = other.relativeLuminance();
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

PaletteColor PaletteColor::mixed(const PaletteColor &other, double amount) const
{
    const double t = clamp01(amount);
    return {red + (other.red - red) * t, green + (other.green - green) * t, blue + (other.blue - blue) * t};
}

PaletteColor::Hsl PaletteColor::hsl() const
{
    const double maximum = std::max({red, green, blue});
    const double minimum = std::min({red, green, blue});
    const double lightness = (maximum + minimum) / 2;
    const double delta = maximum - minimum;
    if (delta <= 1e-9)
        return {0, 0, lightness};
    const double saturation = delta / (1 - std::abs(2 * lightness - 1));
    double hue;
    if (maximum == red)
        hue = std::fmod((green - blue) / delta, 6.0);
    else if (maximum == green)
        hue = (blue - red) / delta + 2;
    else
        hue = (red - green) / delta + 4;
    hue /= 6;
    if (hue < 0)
        hue += 1;
    return {hue, std::min(1.0, saturation), lightness};
}

PaletteColor PaletteColor::fromHsl(double hue, double saturation, double lightness)
{
    const double s = clamp01(saturation);
    const double l = clamp01(lightness);
    const double chroma = (1 - std::abs(2 * l - 1)) * s;
    const double h = (hue - std::floor(hue)) * 6;
    const double x = chroma * (1 - std::abs(std::fmod(h, 2.0) - 1));
    double r, g, b;
    if (h < 1) {
        r = chroma; g = x; b = 0;
    } else if (h < 2) {
        r = x; g = chroma; b = 0;
    } else if (h < 3) {
        r = 0; g = chroma; b = x;
    } else if (h < 4) {
        r = 0; g = x; b = chroma;
    } else if (h < 5) {
        r = x; g = 0; b = chroma;
    } else {
        r = chroma; g = 0; b = x;
    }
    const double m = l - chroma / 2;
    return {r + m, g + m, b + m};
}

PaletteColor PaletteColor::withLuminance(double target, std::optional<double> saturation) const
{
    // Luminance grows with HSL lightness for a fixed hue and saturation, so a bisection finds it.
    const Hsl own = hsl();
    const double s = saturation.value_or(own.saturation);
    double low = 0;
    double high = 1;
    for (int i = 0; i < 32; ++i) {
        const double middle = (low + high) / 2;
        if (fromHsl(own.hue, s, middle).relativeLuminance() < target)
            low = middle;
        else
            high = middle;
    }
    return fromHsl(own.hue, s, (low + high) / 2);
}

QString PaletteColor::name() const
{
    const auto byte = [](double v) { return int(std::lround(v * 255)); };
    return u"#%1%2%3"_s.arg(byte(red), 2, 16, QChar(u'0')).arg(byte(green), 2, 16, QChar(u'0')).arg(byte(blue), 2, 16, QChar(u'0'));
}

namespace PhotoPalette {

std::optional<PaletteColor> dominant(const std::vector<PaletteColor> &pixels)
{
    if (pixels.empty())
        return std::nullopt;
    // 12 hue families of 30°, and one for greys.
    std::array<double, 13> weights{};
    std::array<std::array<double, 3>, 13> sums{};
    for (const auto &pixel : pixels) {
        const auto [hue, saturation, lightness] = pixel.hsl();
        const double chroma = saturation * (1 - std::abs(2 * lightness - 1));
        const int bin = chroma < neutralChroma ? 12 : std::min(11, int(hue * 12));
        const double weight = 0.15 + chroma * 2;
        weights[size_t(bin)] += weight;
        sums[size_t(bin)][0] += pixel.red * weight;
        sums[size_t(bin)][1] += pixel.green * weight;
        sums[size_t(bin)][2] += pixel.blue * weight;
    }
    double total = 0;
    for (const double w : weights)
        total += w;
    int colourful = 0;
    for (int i = 1; i < 12; ++i) {
        if (weights[size_t(i)] > weights[size_t(colourful)])
            colourful = i;
    }
    const int chosen = weights[size_t(colourful)] >= total * colourShare ? colourful : 12;
    const double weight = weights[size_t(chosen)];
    if (weight <= 0)
        return std::nullopt;
    return PaletteColor(sums[size_t(chosen)][0] / weight, sums[size_t(chosen)][1] / weight, sums[size_t(chosen)][2] / weight);
}

} // namespace PhotoPalette

namespace PhotoTint {

PaletteColor text(PhotoTintRole role)
{
    return role == PhotoTintRole::HeaderLight ? PaletteColor::black() : PaletteColor::white();
}

static double luminance(PhotoTintRole role)
{
    switch (role) {
    case PhotoTintRole::Backdrop: return 0.012;
    case PhotoTintRole::Ambient: return 0.03;
    case PhotoTintRole::HeaderLight: return 0.72;
    case PhotoTintRole::HeaderDark: return 0.028;
    case PhotoTintRole::Scrim: return 0.012;
    }
    return 0.012;
}

/// On a dark role a grey photo stays close to black: the tint is there to carry a colour.
static double luminance(PhotoTintRole role, double saturation)
{
    if (text(role) != PaletteColor::white())
        return luminance(role);
    return luminance(role) * (0.35 + 0.65 * std::min(1.0, saturation / 0.3));
}

double maximumSaturation(PhotoTintRole role)
{
    switch (role) {
    case PhotoTintRole::Backdrop: return 0.55;
    case PhotoTintRole::Ambient: return 0.7;
    case PhotoTintRole::HeaderLight: return 0.45;
    case PhotoTintRole::HeaderDark: return 0.5;
    case PhotoTintRole::Scrim: return 0.6;
    }
    return 0.5;
}

PaletteColor tone(PhotoTintRole role, const PaletteColor &dominant)
{
    const double ownSaturation = dominant.hsl().saturation;
    const double saturation = std::min(ownSaturation, maximumSaturation(role));
    PaletteColor toned = dominant.withLuminance(luminance(role, ownSaturation), saturation);
    // The bisection lands within a hair of the target; make sure rounding never costs readability.
    const PaletteColor onTop = text(role);
    for (int step = 0; toned.contrast(onTop) < minimumContrast && step < 20; ++step)
        toned = toned.mixed(onTop == PaletteColor::white() ? PaletteColor::black() : PaletteColor::white(), 0.15);
    return toned;
}

std::optional<PhotoTintRole> roleFromString(const QString &name)
{
    if (name == u"backdrop")
        return PhotoTintRole::Backdrop;
    if (name == u"ambient")
        return PhotoTintRole::Ambient;
    if (name == u"headerLight")
        return PhotoTintRole::HeaderLight;
    if (name == u"headerDark")
        return PhotoTintRole::HeaderDark;
    if (name == u"scrim")
        return PhotoTintRole::Scrim;
    return std::nullopt;
}

} // namespace PhotoTint

} // namespace ncp::domain
