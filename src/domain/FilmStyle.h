// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// How a memory film is told (SPEC-2026-11-27 §7.1 → Apple §16.6 FS-2): the pacing, the transitions, the camera, the
// picture's look and the mood of its music. Chosen in the film's player, remembered per memory, applied to the video
// export too. Ported from photos-apple: PhotosDomain/FilmStyle.swift.

#pragma once

#include <QString>

#include <array>
#include <cstdint>
#include <optional>

namespace ncp::domain {

struct FilmRhythm;

/// The mood of a style's own score (`FilmScore`).
enum class FilmMood { Cinematic, Upbeat, Nostalgic, HomeMovie, Ambient };

/// A picture look of a film style, applied in the same way by the player and the video export: colour (saturation,
/// contrast, brightness, warmth, faded blacks), a vignette, and for the home-movie look grain, a jittering gate and
/// flickering light that change with every film frame (18 a second, as Super 8 ran).
struct FilmLook
{
    /// 1 unchanged, 0 monochrome.
    double saturation = 1;
    /// 1 unchanged.
    double contrast = 1;
    /// Added to every channel (−1…1).
    double brightness = 0;
    /// Shifts the colours towards amber (positive) or blue (negative).
    double warmth = 0;
    /// Lifts the blacks: 0 none, 0.1 a faded print.
    double fade = 0;
    /// How dark the corners get (0…1).
    double vignette = 0;
    /// How strong the grain is (0…1).
    double grain = 0;
    /// How far the frame jumps, as a share of the frame's height.
    double jitter = 0;
    /// How much the light varies from frame to frame (0…1).
    double flicker = 0;

    /// The home movie's frame rate: grain, gate and light change this often.
    static constexpr double filmFrameRate = 18.0;

    /// The pictures' colours are changed.
    bool gradesColour() const;
    /// Changes from frame to frame (grain, jitter, flicker).
    bool isAnimated() const;
    /// The film frame at `time`.
    static int frame(double time);
    struct Offset
    {
        double x = 0;
        double y = 0;
        bool operator==(const Offset &) const = default;
    };
    /// How far the gate is off at `time`, as a share of the frame's height; mostly small, now and then a jump.
    Offset jitterOffset(double time) const;
    /// How bright the frame is at `time` (1: unchanged).
    double light(double time) const;
    /// Where the grain pattern is placed at `time` (0…1 across and down): it changes with each film frame.
    Offset grainOffset(double time) const;
    /// The frame is drawn this much larger, so the jittering gate never shows an edge.
    double overscan() const { return 1 + jitter * 6; }
    /// A deterministic value in 0..<1 for `seed` (SplitMix64): the same film looks the same in the player and the video.
    static double noise(std::uint64_t seed);

    using Matrix = std::array<std::array<double, 4>, 3>;
    /// The colour change as a matrix (rows r, g, b; columns r, g, b, bias): saturation around the luma, contrast around
    /// mid grey, brightness, warmth, then faded blacks.
    Matrix colourMatrix() const;
    struct Rgb
    {
        double r = 0;
        double g = 0;
        double b = 0;
    };
    /// Applies `colourMatrix` to one colour (0…1), clamped.
    Rgb graded(Rgb rgb) const;

    bool operator==(const FilmLook &) const = default;
};

/// A film style.
enum class FilmStyle { Cinematic, Upbeat, BlackAndWhite, SuperEight, Calm };

namespace FilmStyles {
constexpr FilmStyle standard = FilmStyle::Cinematic;
constexpr std::array<FilmStyle, 5> all{FilmStyle::Cinematic, FilmStyle::Upbeat, FilmStyle::BlackAndWhite, FilmStyle::SuperEight,
                                       FilmStyle::Calm};

/// About how long a picture stays on screen (seconds); the beat decides the exact length.
double shotSeconds(FilmStyle style);
/// A favourite stays this many times as long (never longer than `longestFavourite`).
int favouriteFactor(FilmStyle style);
/// Favourites are never held longer than this.
double longestFavourite(FilmStyle style);
/// The cross-fade of the steady rhythm (no music, or no clear beat), seconds.
double steadyCrossfade(FilmStyle style);
/// With music: within a day or stop the pictures cut on the beat; false: every picture dissolves in.
bool cutsWithinChapter(FilmStyle style);
/// With music: how many beats the dissolve into a new day (or every picture) lasts.
double musicalDissolveBeats(FilmStyle style);
/// How far the camera moves in (1: not at all).
double zoom(FilmStyle style);
/// The steady rhythm of this style: four beats a picture.
FilmRhythm steadyRhythm(FilmStyle style);
FilmLook look(FilmStyle style);
FilmMood score(FilmStyle style);

/// The stored name ("cinematic", "upbeat", "blackAndWhite", "superEight", "calm"), as the Apple app's raw values.
QString name(FilmStyle style);
std::optional<FilmStyle> fromName(const QString &name);
} // namespace FilmStyles

} // namespace ncp::domain
