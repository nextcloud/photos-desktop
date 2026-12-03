// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Through the years" (SPEC-2026-11-27 §7.1 → Apple §16.6 FS-1): a time-lapse of one named person's face across the
// years. One photo per month (or season, or year for long spans), the face turned so the eyes are level and scaled and
// moved so the eyes are in the same place in every frame; the frames dissolve into each other with the date and the
// age. Pure selection, geometry and wording. Without face landmarks on this platform, the eyes are estimated from
// Recognize's face box (the Apple app's fallback). Ported from photos-apple: PhotosDomain/ThroughTheYears.swift.

#pragma once

#include "DateText.h"
#include "FilmCamera.h"
#include "FilmPlan.h"

#include <optional>
#include <vector>

namespace ncp::domain::ThroughTheYears {

/// A photo of the person, as Recognize found them in it.
struct Sample
{
    qint64 fileId = 0;
    /// Unix seconds.
    double date = 0;
    /// The person's face in the photo (Recognize's box: 0…1, origin top left), nothing when unknown.
    std::optional<FilmCrop> face;
    bool isFavorite = false;
    /// Width / height of the photo.
    double aspectRatio = 4.0 / 3;
};

/// How finely the years are divided: one photo each.
enum class Period { Month, Season, Year };
int months(Period period);

/// At most this many frames.
constexpr int frameLimit = 120;
/// At least this many periods with a photo, or there is nothing to watch grow.
constexpr int minimumFrames = 3;
/// A face smaller than this share of the photo's width is used only when the period has nothing better.
constexpr double smallFace = 0.06;
/// A Recognize box needs at least this width for estimated eyes.
constexpr double smallestEstimatedFace = 0.08;

/// Months while the photos span up to four years, then seasons up to twelve years, then years.
Period period(const std::vector<Sample> &samples, const CalendarContext &calendar = {});
/// The start of the period `date` falls into.
QDateTime periodStart(const QDateTime &date, Period period, const CalendarContext &calendar = {});

/// A frame of the film: the photo chosen for a period.
struct Pick
{
    Sample sample;
    /// The start of the period it stands for.
    QDateTime period;
};

/// The best photo of each period, oldest first; too many periods are thinned evenly to `limit`.
std::vector<Pick> pick(const std::vector<Sample> &samples, std::optional<Period> period = std::nullopt, int limit = frameLimit,
                       const CalendarContext &calendar = {});
/// Every period's photos, best first (up to `perPeriod`), periods oldest first and thinned evenly to `limit`.
std::vector<std::vector<Pick>> candidates(const std::vector<Sample> &samples, std::optional<Period> period = std::nullopt,
                                          int limit = frameLimit, int perPeriod = 3, const CalendarContext &calendar = {});
/// How well a photo shows the face: its size (up to a portrait's), how central it is, favourites first.
double score(const Sample &sample);

struct Point
{
    double x = 0;
    double y = 0;
};

/// Where a face's eyes are in its photo (pixels, origin top left), left and right as they appear in the photo.
struct Eyes
{
    Point left;
    Point right;
    Eyes(Point a, Point b);
    double distance() const;
    Point middle() const;
    /// The tilt of the line through the eyes (radians, positive: the right eye is lower).
    double angle() const;
    /// Where the eyes about are in a face box (pixels), when no landmarks were found.
    static Eyes estimated(const FilmCrop &box, double imageWidth, double imageHeight);
};

/// Where the eyes go in every frame: their middle at this share of the frame's width and height…
constexpr Point eyeLine{0.5, 0.42};
/// …and this far apart, as a share of the frame's shorter side.
constexpr double eyeDistance = 0.17;

/// A similarity transform from photo pixels to frame pixels: x' = a·x − b·y + tx, y' = b·x + a·y + ty.
struct Transform
{
    double a = 1;
    double b = 0;
    double tx = 0;
    double ty = 0;
    Point apply(Point point) const { return {a * point.x - b * point.y + tx, b * point.x + a * point.y + ty}; }
    double scale() const;
    double rotation() const;
};

/// Turns, scales and moves a photo so its eyes are level, `eyeDistance` apart and centred on `eyeLine` in a frame of
/// `width` × `height` pixels.
Transform alignment(const Eyes &eyes, double width, double height);
/// How much of the frame the photo covers once aligned (0…1), sampled on a grid.
double coverage(const Transform &transform, double imageWidth, double imageHeight, double width, double height);

/// How fast the faces change.
enum class Speed { Slow, Normal, Fast };
/// Seconds per face.
double hold(Speed speed);
/// The dissolve into the next face: most of the time on screen, so the face seems to grow up.
double crossfade(Speed speed);
/// The film of `frames` faces with a title first (card 0).
FilmPlan plan(int frames, Speed speed);

struct Age
{
    /// Whole years from 2 on…
    std::optional<int> years;
    /// …months below that.
    std::optional<int> months;
    bool operator==(const Age &) const = default;
};
/// The age on `date` of someone born on `birthday`; nothing before birth.
std::optional<Age> age(const QDateTime &date, const QDate &birthday, const CalendarContext &calendar = {});

} // namespace ncp::domain::ThroughTheYears
