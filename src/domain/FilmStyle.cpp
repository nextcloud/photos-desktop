// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/FilmStyle.swift.

#include "FilmStyle.h"

#include "FilmPlan.h"

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::domain {

bool FilmLook::gradesColour() const
{
    return saturation != 1 || contrast != 1 || brightness != 0 || warmth != 0 || fade != 0;
}

bool FilmLook::isAnimated() const
{
    return grain > 0 || jitter > 0 || flicker > 0;
}

int FilmLook::frame(double time)
{
    return int(std::floor(std::max(0.0, time) * filmFrameRate));
}

double FilmLook::noise(std::uint64_t seed)
{
    std::uint64_t z = seed + 0x9E3779B97F4A7C15ULL;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z = z ^ (z >> 31);
    return double(z >> 11) / double(std::uint64_t(1) << 53);
}

FilmLook::Offset FilmLook::jitterOffset(double time) const
{
    if (jitter <= 0)
        return {0, 0};
    const auto f = std::uint64_t(frame(time));
    const double a = noise(f * 2 + 1);
    const double b = noise(f * 2 + 2);
    // Every few frames the film jumps a little further, as a worn gate does.
    const double jump = noise(f * 7 + 3) > 0.9 ? 2.5 : 1;
    return {(a - 0.5) * jitter * 0.6, (b - 0.5) * jitter * 2 * jump};
}

double FilmLook::light(double time) const
{
    if (flicker <= 0)
        return 1;
    return 1 - flicker * noise(std::uint64_t(frame(time)) * 3 + 11);
}

FilmLook::Offset FilmLook::grainOffset(double time) const
{
    const auto f = std::uint64_t(frame(time));
    return {noise(f * 5 + 17), noise(f * 5 + 19)};
}

FilmLook::Matrix FilmLook::colourMatrix() const
{
    // Saturation (Rec. 709 luma).
    const double lr = 0.2126;
    const double lg = 0.7152;
    const double lb = 0.0722;
    const double s = saturation;
    Matrix m{{{lr * (1 - s) + s, lg * (1 - s), lb * (1 - s), 0},
              {lr * (1 - s), lg * (1 - s) + s, lb * (1 - s), 0},
              {lr * (1 - s), lg * (1 - s), lb * (1 - s) + s, 0}}};
    // Contrast around 0.5 and brightness.
    for (auto &row : m) {
        for (int column = 0; column < 3; ++column)
            row[size_t(column)] *= contrast;
        row[3] = row[3] * contrast + 0.5 * (1 - contrast) + brightness;
    }
    // Warmth: more red, a little more green, less blue.
    const std::array<double, 3> gains{1 + warmth * 0.55, 1 + warmth * 0.12, 1 - warmth * 0.6};
    for (size_t row = 0; row < 3; ++row) {
        for (auto &value : m[row])
            value *= gains[row];
    }
    // Faded blacks: out = fade + in × (1 − fade).
    for (auto &row : m) {
        for (auto &value : row)
            value *= 1 - fade;
        row[3] += fade;
    }
    return m;
}

FilmLook::Rgb FilmLook::graded(Rgb rgb) const
{
    const Matrix m = colourMatrix();
    auto channel = [&](size_t row) {
        return std::clamp(m[row][0] * rgb.r + m[row][1] * rgb.g + m[row][2] * rgb.b + m[row][3], 0.0, 1.0);
    };
    return {channel(0), channel(1), channel(2)};
}

namespace FilmStyles {

double shotSeconds(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Cinematic: return 3.4;
    case FilmStyle::Upbeat: return 1.8;
    case FilmStyle::BlackAndWhite: return 3.8;
    case FilmStyle::SuperEight: return 2.6;
    case FilmStyle::Calm: return 5.2;
    }
    return 3.4;
}

int favouriteFactor(FilmStyle style)
{
    return style == FilmStyle::Calm ? 1 : 2;
}

double longestFavourite(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Upbeat: return 4;
    case FilmStyle::Calm: return 6;
    default: return 7;
    }
}

double steadyCrossfade(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Cinematic: return 0.8;
    case FilmStyle::Upbeat: return 0.3;
    case FilmStyle::BlackAndWhite: return 1.1;
    case FilmStyle::SuperEight: return 0.45;
    case FilmStyle::Calm: return 1.8;
    }
    return 0.8;
}

bool cutsWithinChapter(FilmStyle style)
{
    return style != FilmStyle::Calm;
}

double musicalDissolveBeats(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Cinematic:
    case FilmStyle::BlackAndWhite: return 1;
    case FilmStyle::Upbeat:
    case FilmStyle::SuperEight: return 0.5;
    case FilmStyle::Calm: return 2;
    }
    return 1;
}

double zoom(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Cinematic: return 1.15;
    case FilmStyle::Upbeat: return 1.22;
    case FilmStyle::BlackAndWhite: return 1.12;
    case FilmStyle::SuperEight: return 1.1;
    case FilmStyle::Calm: return 1.08;
    }
    return 1.15;
}

FilmRhythm steadyRhythm(FilmStyle style)
{
    return style == FilmStyle::Cinematic ? FilmRhythm::steady() : FilmRhythm{shotSeconds(style) / 4, 0, false};
}

FilmLook look(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Cinematic: return {};
    case FilmStyle::Upbeat: return {.saturation = 1.18, .contrast = 1.07, .brightness = 0.01, .warmth = 0.03};
    case FilmStyle::BlackAndWhite:
        return {.saturation = 0, .contrast = 1.2, .brightness = -0.01, .fade = 0.035, .vignette = 0.35, .grain = 0.14};
    case FilmStyle::SuperEight:
        return {.saturation = 0.82, .contrast = 1.06, .brightness = 0.02, .warmth = 0.14, .fade = 0.09, .vignette = 0.6,
                .grain = 0.38, .jitter = 0.0035, .flicker = 0.05};
    case FilmStyle::Calm:
        return {.saturation = 0.9, .contrast = 0.95, .brightness = 0.015, .warmth = 0.05, .fade = 0.04, .vignette = 0.18};
    }
    return {};
}

FilmMood score(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Cinematic: return FilmMood::Cinematic;
    case FilmStyle::Upbeat: return FilmMood::Upbeat;
    case FilmStyle::BlackAndWhite: return FilmMood::Nostalgic;
    case FilmStyle::SuperEight: return FilmMood::HomeMovie;
    case FilmStyle::Calm: return FilmMood::Ambient;
    }
    return FilmMood::Cinematic;
}

QString name(FilmStyle style)
{
    switch (style) {
    case FilmStyle::Cinematic: return u"cinematic"_s;
    case FilmStyle::Upbeat: return u"upbeat"_s;
    case FilmStyle::BlackAndWhite: return u"blackAndWhite"_s;
    case FilmStyle::SuperEight: return u"superEight"_s;
    case FilmStyle::Calm: return u"calm"_s;
    }
    return u"cinematic"_s;
}

std::optional<FilmStyle> fromName(const QString &value)
{
    for (const FilmStyle style : all) {
        if (name(style) == value)
            return style;
    }
    return std::nullopt;
}

} // namespace FilmStyles

} // namespace ncp::domain
