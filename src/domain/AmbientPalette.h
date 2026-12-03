// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Colour from the photo (SPEC-2026-11-27 §7.1 row §16.8; Apple §16.8.1): the dominant colour of a handful of a photo's
// pixels (a decoded BlurHash or a tiny preview), and toned versions of it for the viewer's backdrop and header washes
// that keep text on them readable (≥ 7:1, WCAG AAA). Ported from photos-apple: PhotosDomain/PhotoPalette.swift.

#pragma once

#include <QString>

#include <array>
#include <optional>
#include <vector>

namespace ncp::domain {

/// A colour in sRGB, each channel 0…1.
struct PaletteColor
{
    double red = 0;
    double green = 0;
    double blue = 0;

    PaletteColor() = default;
    PaletteColor(double r, double g, double b);
    static PaletteColor fromBytes(int r, int g, int b) { return PaletteColor(r / 255.0, g / 255.0, b / 255.0); }
    static PaletteColor fromHsl(double hue, double saturation, double lightness);
    static PaletteColor black() { return {0, 0, 0}; }
    static PaletteColor white() { return {1, 1, 1}; }

    /// WCAG 2 relative luminance.
    double relativeLuminance() const;
    /// WCAG 2 contrast ratio (1…21).
    double contrast(const PaletteColor &other) const;
    /// `amount` 0 is this colour, 1 is `other`.
    PaletteColor mixed(const PaletteColor &other, double amount) const;
    struct Hsl
    {
        double hue = 0;
        double saturation = 0;
        double lightness = 0;
    };
    /// Hue 0…1 (fraction of the colour wheel), saturation and lightness 0…1.
    Hsl hsl() const;
    /// The same hue and saturation (or `saturation`) at the lightness whose relative luminance is closest to `target`.
    PaletteColor withLuminance(double target, std::optional<double> saturation = std::nullopt) const;
    /// "#rrggbb".
    QString name() const;

    bool operator==(const PaletteColor &) const = default;
};

namespace PhotoPalette {
/// Pixels below this chroma count as grey.
inline constexpr double neutralChroma = 0.08;
/// A colourful hue must hold at least this share of the weight to win over grey.
inline constexpr double colourShare = 0.2;
/// The dominant colour: the mean of the hue family that carries most weight, where colourful pixels weigh more than
/// grey ones. Grey photos give their mean grey. Nothing for no pixels.
std::optional<PaletteColor> dominant(const std::vector<PaletteColor> &pixels);
} // namespace PhotoPalette

/// Where a photo's colour is used, and how it is toned for that place.
enum class PhotoTintRole {
    /// The viewer's backdrop behind the photo, under white bars and buttons.
    Backdrop,
    /// The base of an ambient glow (a little brighter than `Backdrop`).
    Ambient,
    /// The wash behind a header in a light theme, under black text.
    HeaderLight,
    /// The wash behind a header in a dark theme, under white text.
    HeaderDark,
    /// The gradient under white titles on a card.
    Scrim
};

namespace PhotoTint {
inline constexpr std::array<PhotoTintRole, 5> allRoles{PhotoTintRole::Backdrop, PhotoTintRole::Ambient, PhotoTintRole::HeaderLight,
                                                       PhotoTintRole::HeaderDark, PhotoTintRole::Scrim};
/// The text colour drawn on a role.
PaletteColor text(PhotoTintRole role);
/// The least contrast with the text the toned colour keeps.
inline constexpr double minimumContrast = 7;
double maximumSaturation(PhotoTintRole role);
/// The photo's dominant colour toned for a role: its hue, a calmer saturation, a fixed luminance, and never less contrast
/// with the text on it than `minimumContrast`.
PaletteColor tone(PhotoTintRole role, const PaletteColor &dominant);
/// "backdrop", "ambient", "headerLight", "headerDark", "scrim".
std::optional<PhotoTintRole> roleFromString(const QString &name);
} // namespace PhotoTint

} // namespace ncp::domain
