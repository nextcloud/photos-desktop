// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The camera of a memory film (SPEC-2026-11-27 §7.1 → Apple §15.1): windows onto a picture, the slow Ken Burns move
// over a still picture, and the camera of a map flight between two stops of a trip. Pure geometry, shared by the player
// and the video export so both show the same film. Ported from photos-apple: PhotosDomain/KenBurns.swift and MapFlight
// in PhotosDomain/MemoryFilm.swift.

#pragma once

#include "MapClusters.h"

#include <optional>

namespace ncp::domain {

/// A window onto a picture, in the picture's own coordinates: 0…1 across and down, the origin at the top left. A window
/// may reach outside the picture (a portrait photo fitted into a landscape film); the part outside is filled with a
/// blurred copy of the picture.
struct FilmCrop
{
    double x = 0;
    double y = 0;
    double width = 1;
    double height = 1;

    static FilmCrop full() { return {0, 0, 1, 1}; }
    double midX() const { return x + width / 2; }
    double midY() const { return y + height / 2; }
    double maxX() const { return x + width; }
    double maxY() const { return y + height; }

    /// The window between `this` (0) and `other` (1).
    FilmCrop interpolated(const FilmCrop &other, double amount) const;
    /// The smallest window containing both.
    FilmCrop united(const FilmCrop &other) const;
    /// Grown around its middle by `factor`, kept inside the picture.
    FilmCrop expanded(double factor) const;

    bool operator==(const FilmCrop &) const = default;
};

/// A point in a picture or map picture (0…1, origin top left).
struct FilmPoint
{
    double x = 0;
    double y = 0;
    bool operator==(const FilmPoint &) const = default;
};

namespace KenBurns {
/// Filling the frame must keep at least this share of a picture; otherwise it is shown whole.
constexpr double minimumCoverage = 0.55;
/// How far the camera zooms in (1.15: the closer window is 1/1.15 of the wide one).
constexpr double zoom = 1.15;
/// The zoom of a pan: just enough to have room to move.
constexpr double panZoom = 1.08;

/// A move from one window to another while the picture is on screen.
struct Motion
{
    FilmCrop from;
    FilmCrop to;
    /// The picture is shown whole (letterboxed with a blurred fill), because filling the frame would cut away too much.
    bool fits = false;

    /// The window at `progress` (0…1) of the picture's time on screen, eased so the move starts and ends gently.
    FilmCrop crop(double progress) const;
    bool operator==(const Motion &) const = default;
};

struct Base
{
    FilmCrop crop;
    bool fits = false;
};

/// Smoothstep: slow at both ends.
double ease(double value);
/// The window that fills the frame with the picture, or (`fits`) shows all of it.
Base base(double imageAspect, double viewportAspect);
/// The move for a picture. `focus` is the region to frame (faces, else the salient part), in picture coordinates;
/// `seed` varies the kind of move from picture to picture; `still` (Reduce Motion) keeps the camera still; `closeness`
/// is how far the camera moves in (a film style's zoom).
Motion motion(double imageAspect, double viewportAspect, const std::optional<FilmCrop> &focus, int seed, bool still,
              double closeness = zoom);
/// A window `zoom` times closer than `base`, centred on `focus` (else the middle) as far as `base` allows, and never so
/// close that the focus does not fit in it.
FilmCrop window(const FilmCrop &base, double zoom, const std::optional<FilmCrop> &focus);
/// A focus inside the picture, or nothing for an empty or nonsensical one.
std::optional<FilmCrop> valid(const FilmCrop &focus);
/// A square window round a face, for the round people pictures.
FilmCrop square(const FilmCrop &focus, double imageAspect);
} // namespace KenBurns

/// The camera and the plane of a map flight (Apple §15.1), over a map picture that shows both stops with room around
/// them (`region`). The camera starts close over the first stop, pulls back until both are in view, and comes down over
/// the second; the route is drawn as an arc behind the plane. Positions are in the map picture's coordinates.
namespace MapFlight {
/// How close the camera is over a stop, compared with the whole map.
constexpr double closeZoom = 1.8;

struct Region
{
    double centreLatitude = 0;
    double centreLongitude = 0;
    double latitudeSpan = 0;
    double longitudeSpan = 0;
};

/// The map region a flight's picture shows: both stops with a margin, never smaller than a city, with the span's aspect
/// matching the film's frame.
Region region(const GeoPoint &from, const GeoPoint &to, double aspect);
/// Where a coordinate is in a picture of `region` (0…1, origin top left; equirectangular, good enough for a trip).
FilmPoint place(const GeoPoint &point, const Region &region);
/// The camera's window at `progress` (0…1).
FilmCrop camera(double progress, FilmPoint from, FilmPoint to, bool still);
/// How far along the route the plane is at `progress`: it waits a moment at both ends.
double travelled(double progress);
/// A point of the route's arc (`amount` 0…1): a quadratic curve bowing to the side by a fifth of its length.
FilmPoint point(double amount, FilmPoint from, FilmPoint to);
} // namespace MapFlight

} // namespace ncp::domain
