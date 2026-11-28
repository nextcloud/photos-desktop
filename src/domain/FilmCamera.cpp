// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/KenBurns.swift, PhotosDomain/MemoryFilm.swift (MapFlight).

#include "FilmCamera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ncp::domain {

FilmCrop FilmCrop::interpolated(const FilmCrop &other, double amount) const
{
    return {x + (other.x - x) * amount, y + (other.y - y) * amount, width + (other.width - width) * amount,
            height + (other.height - height) * amount};
}

FilmCrop FilmCrop::united(const FilmCrop &other) const
{
    const double left = std::min(x, other.x);
    const double top = std::min(y, other.y);
    return {left, top, std::max(maxX(), other.maxX()) - left, std::max(maxY(), other.maxY()) - top};
}

FilmCrop FilmCrop::expanded(double factor) const
{
    const double grownWidth = std::min(1.0, width * factor);
    const double grownHeight = std::min(1.0, height * factor);
    const double left = std::min(std::max(0.0, midX() - grownWidth / 2), 1 - grownWidth);
    const double top = std::min(std::max(0.0, midY() - grownHeight / 2), 1 - grownHeight);
    return {left, top, grownWidth, grownHeight};
}

namespace KenBurns {

double ease(double value)
{
    return value * value * (3 - 2 * value);
}

FilmCrop Motion::crop(double progress) const
{
    return from.interpolated(to, ease(std::clamp(progress, 0.0, 1.0)));
}

Base base(double imageAspect, double viewportAspect)
{
    const double image = imageAspect > 0 && std::isfinite(imageAspect) ? imageAspect : 1;
    const double viewport = viewportAspect > 0 && std::isfinite(viewportAspect) ? viewportAspect : 16.0 / 9;
    // Cover: one side is the whole picture, the other a part of it.
    const double coverWidth = image >= viewport ? viewport / image : 1;
    const double coverHeight = image >= viewport ? 1 : image / viewport;
    if (coverWidth * coverHeight >= minimumCoverage)
        return {{(1 - coverWidth) / 2, (1 - coverHeight) / 2, coverWidth, coverHeight}, false};
    // Fit: one side is the whole picture, the other reaches beyond it.
    const double fitWidth = image >= viewport ? 1 : viewport / image;
    const double fitHeight = image >= viewport ? image / viewport : 1;
    return {{(1 - fitWidth) / 2, (1 - fitHeight) / 2, fitWidth, fitHeight}, true};
}

Motion motion(double imageAspect, double viewportAspect, const std::optional<FilmCrop> &focus, int seed, bool still,
              double closeness)
{
    const auto [baseCrop, fits] = base(imageAspect, viewportAspect);
    if (still)
        return {baseCrop, baseCrop, fits};
    const std::optional<FilmCrop> target = focus ? valid(*focus) : std::nullopt;
    const FilmCrop close = window(baseCrop, closeness, target);
    const double pan = std::min(panZoom, closeness);
    switch (std::abs(seed) % 3) {
    case 0: return {baseCrop, close, fits};
    case 1: return {close, baseCrop, fits};
    default: {
        // A pan ends on the focus; it starts on the far side of the picture from it.
        const FilmCrop end = window(baseCrop, pan, target);
        const FilmCrop startCentre{2 * baseCrop.midX() - end.midX(), 2 * baseCrop.midY() - end.midY(), 0, 0};
        FilmCrop start = window(baseCrop, pan, startCentre);
        if (std::abs(start.midX() - end.midX()) < 0.02 && std::abs(start.midY() - end.midY()) < 0.02) {
            // Nothing to pan across (the focus is in the middle): drift sideways instead.
            const double side = seed % 2 == 0 ? 1.0 : -1.0;
            start = window(baseCrop, pan, FilmCrop{baseCrop.midX() + side * baseCrop.width, baseCrop.midY(), 0, 0});
        }
        return {start, end, fits};
    }
    }
}

FilmCrop window(const FilmCrop &base, double zoomFactor, const std::optional<FilmCrop> &focus)
{
    double factor = zoomFactor;
    if (focus && focus->width > 0 && focus->height > 0)
        factor = std::min({factor, base.width / focus->width, base.height / focus->height});
    factor = std::max(1.0, factor);
    const double width = base.width / factor;
    const double height = base.height / factor;
    const double centreX = focus ? focus->midX() : base.midX();
    const double centreY = focus ? focus->midY() : base.midY();
    const double left = std::min(std::max(base.x, centreX - width / 2), base.maxX() - width);
    const double top = std::min(std::max(base.y, centreY - height / 2), base.maxY() - height);
    return {left, top, width, height};
}

std::optional<FilmCrop> valid(const FilmCrop &focus)
{
    const double left = std::max(0.0, focus.x);
    const double top = std::max(0.0, focus.y);
    const double right = std::min(1.0, focus.maxX());
    const double bottom = std::min(1.0, focus.maxY());
    if (!(right > left) || !(bottom > top) || !std::isfinite(left) || !std::isfinite(top))
        return std::nullopt;
    return FilmCrop{left, top, right - left, bottom - top};
}

FilmCrop square(const FilmCrop &focus, double imageAspect)
{
    const double aspect = imageAspect > 0 && std::isfinite(imageAspect) ? imageAspect : 1;
    // Square in pixels: the height in picture units is the width times the picture's aspect. The focus already has room
    // around the face; never larger than the biggest square in the picture.
    const double largest = std::min(1.0, 1 / aspect);
    const double width = std::min(largest, std::max(focus.width, focus.height / aspect) * 1.1);
    const double height = width * aspect;
    const double left = std::min(std::max(0.0, focus.midX() - width / 2), 1 - width);
    const double top = std::min(std::max(0.0, focus.midY() - height / 2), 1 - height);
    return {left, top, width, height};
}

} // namespace KenBurns

namespace MapFlight {

Region region(const GeoPoint &from, const GeoPoint &to, double aspect)
{
    Region result;
    result.centreLatitude = (from.latitude + to.latitude) / 2;
    result.centreLongitude = (from.longitude + to.longitude) / 2;
    const double squeeze = std::max(0.2, std::cos(result.centreLatitude * std::numbers::pi / 180));
    double latitudeSpan = std::max(std::abs(from.latitude - to.latitude) * 1.8, 0.3);
    double longitudeSpan = std::max(std::abs(from.longitude - to.longitude) * 1.8, 0.3);
    // Make the region's shape on screen match the frame.
    if (longitudeSpan * squeeze / latitudeSpan < aspect)
        longitudeSpan = latitudeSpan * aspect / squeeze;
    else
        latitudeSpan = longitudeSpan * squeeze / aspect;
    result.latitudeSpan = std::min(latitudeSpan, 170.0);
    result.longitudeSpan = std::min(longitudeSpan, 350.0);
    return result;
}

FilmPoint place(const GeoPoint &point, const Region &region)
{
    return {0.5 + (point.longitude - region.centreLongitude) / region.longitudeSpan,
            0.5 - (point.latitude - region.centreLatitude) / region.latitudeSpan};
}

FilmCrop camera(double progress, FilmPoint from, FilmPoint to, bool still)
{
    const FilmCrop whole = FilmCrop::full();
    if (still)
        return whole;
    const FilmCrop start = KenBurns::window(whole, closeZoom, FilmCrop{from.x, from.y, 0, 0});
    const FilmCrop end = KenBurns::window(whole, closeZoom, FilmCrop{to.x, to.y, 0, 0});
    const double value = std::clamp(progress, 0.0, 1.0);
    if (value < 0.5)
        return start.interpolated(whole, KenBurns::ease(value * 2));
    return whole.interpolated(end, KenBurns::ease((value - 0.5) * 2));
}

double travelled(double progress)
{
    return KenBurns::ease(std::clamp((progress - 0.15) / 0.7, 0.0, 1.0));
}

FilmPoint point(double amount, FilmPoint from, FilmPoint to)
{
    const FilmPoint control{(from.x + to.x) / 2 - (to.y - from.y) * 0.2, (from.y + to.y) / 2 + (to.x - from.x) * 0.2 - 0.04};
    const double t = std::clamp(amount, 0.0, 1.0);
    const double a = (1 - t) * (1 - t);
    const double b = 2 * (1 - t) * t;
    const double c = t * t;
    return {a * from.x + b * control.x + c * to.x, a * from.y + b * control.y + c * to.y};
}

} // namespace MapFlight

} // namespace ncp::domain
