// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/ThroughTheYears.swift.

#include "FilmThroughYears.h"

#include <QMap>

#include <algorithm>
#include <cmath>

namespace ncp::domain::ThroughTheYears {

int months(Period period)
{
    switch (period) {
    case Period::Month: return 1;
    case Period::Season: return 3;
    case Period::Year: return 12;
    }
    return 1;
}

Period period(const std::vector<Sample> &samples, const CalendarContext &calendar)
{
    if (samples.empty())
        return Period::Month;
    const auto [first, last] = std::minmax_element(samples.begin(), samples.end(),
                                                   [](const Sample &a, const Sample &b) { return a.date < b.date; });
    const QDate a = calendar.fromSeconds(first->date).date();
    const QDate b = calendar.fromSeconds(last->date).date();
    // Whole months between the two (as Foundation's month components), plus one.
    int span = (b.year() - a.year()) * 12 + (b.month() - a.month());
    if (b.day() < a.day())
        span -= 1;
    const int count = span + 1;
    if (count <= 48)
        return Period::Month;
    if (count <= 144)
        return Period::Season;
    return Period::Year;
}

QDateTime periodStart(const QDateTime &date, Period period, const CalendarContext &calendar)
{
    const QDate day = calendar.inZone(date).date();
    const int step = months(period);
    const int month = ((day.month() - 1) / step) * step + 1;
    return calendar.date(day.year(), month, 1).value_or(date);
}

double score(const Sample &sample)
{
    if (!sample.face || !(sample.face->width > 0) || !(sample.face->height > 0))
        return sample.isFavorite ? 0.05 : 0;
    const FilmCrop &face = *sample.face;
    // Face width as a share of the photo's shorter side (a portrait counts as much as a close landscape).
    const double shorter = std::min(1.0, 1 / std::max(sample.aspectRatio, 0.01));
    const double size = std::min(face.width / std::max(shorter, 0.01), 0.45);
    const double small = face.width < smallFace ? 0.25 : 1;
    const double offCentre = std::hypot(face.midX() - 0.5, face.midY() - 0.45);
    const double centred = 1 - std::min(offCentre, 0.7) * 0.5;
    return size * small * centred * (sample.isFavorite ? 1.25 : 1);
}

std::vector<std::vector<Pick>> candidates(const std::vector<Sample> &samples, std::optional<Period> wanted, int limit,
                                          int perPeriod, const CalendarContext &calendar)
{
    const Period p = wanted.value_or(period(samples, calendar));
    QMap<QDateTime, std::vector<Sample>> groups;
    for (const auto &sample : samples)
        groups[periodStart(calendar.fromSeconds(sample.date), p, calendar)].push_back(sample);
    std::vector<std::vector<Pick>> result;
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        auto ranked = it.value();
        std::stable_sort(ranked.begin(), ranked.end(), [](const Sample &a, const Sample &b) {
            const double sa = score(a);
            const double sb = score(b);
            return sa != sb ? sa > sb : a.date < b.date;
        });
        std::vector<Pick> picks;
        for (size_t i = 0; i < ranked.size() && int(i) < perPeriod; ++i)
            picks.push_back({ranked[i], it.key()});
        result.push_back(std::move(picks));
    }
    if (int(result.size()) > limit && limit > 1) {
        // Evenly through the years, keeping the first and the last.
        const auto count = result.size();
        std::vector<std::vector<Pick>> thinned;
        for (int i = 0; i < limit; ++i)
            thinned.push_back(result[size_t(std::round(double(i) * double(count - 1) / double(limit - 1)))]);
        result = std::move(thinned);
    }
    return result;
}

std::vector<Pick> pick(const std::vector<Sample> &samples, std::optional<Period> p, int limit, const CalendarContext &calendar)
{
    std::vector<Pick> result;
    for (const auto &group : candidates(samples, p, limit, 3, calendar)) {
        if (!group.empty())
            result.push_back(group.front());
    }
    return result;
}

Eyes::Eyes(Point a, Point b)
    : left(a.x <= b.x ? a : b)
    , right(a.x <= b.x ? b : a)
{
}

double Eyes::distance() const
{
    return std::hypot(right.x - left.x, right.y - left.y);
}

Point Eyes::middle() const
{
    return {(left.x + right.x) / 2, (left.y + right.y) / 2};
}

double Eyes::angle() const
{
    return std::atan2(right.y - left.y, right.x - left.x);
}

Eyes Eyes::estimated(const FilmCrop &box, double imageWidth, double imageHeight)
{
    const double y = (box.y + box.height * 0.4) * imageHeight;
    return Eyes({(box.x + box.width * 0.31) * imageWidth, y}, {(box.x + box.width * 0.69) * imageWidth, y});
}

double Transform::scale() const
{
    return std::hypot(a, b);
}

double Transform::rotation() const
{
    return std::atan2(b, a);
}

Transform alignment(const Eyes &eyes, double width, double height)
{
    const double target = eyeDistance * std::min(width, height);
    const double scale = target / std::max(eyes.distance(), 0.0001);
    // Rotate by −angle: the eyes become level.
    const double a = scale * std::cos(-eyes.angle());
    const double b = scale * std::sin(-eyes.angle());
    const Point middle = eyes.middle();
    const Point destination{eyeLine.x * width, eyeLine.y * height};
    return {a, b, destination.x - (a * middle.x - b * middle.y), destination.y - (b * middle.x + a * middle.y)};
}

double coverage(const Transform &transform, double imageWidth, double imageHeight, double width, double height)
{
    // The inverse transform maps frame pixels back into the photo.
    const double scale2 = transform.a * transform.a + transform.b * transform.b;
    if (!(scale2 > 0))
        return 0;
    int inside = 0;
    constexpr int steps = 12;
    for (int row = 0; row < steps; ++row) {
        for (int column = 0; column < steps; ++column) {
            const double x = (double(column) + 0.5) / steps * width - transform.tx;
            const double y = (double(row) + 0.5) / steps * height - transform.ty;
            const double px = (transform.a * x + transform.b * y) / scale2;
            const double py = (-transform.b * x + transform.a * y) / scale2;
            if (px >= 0 && py >= 0 && px <= imageWidth && py <= imageHeight)
                inside += 1;
        }
    }
    return double(inside) / double(steps * steps);
}

double hold(Speed speed)
{
    switch (speed) {
    case Speed::Slow: return 1.6;
    case Speed::Normal: return 1.0;
    case Speed::Fast: return 0.55;
    }
    return 1.0;
}

double crossfade(Speed speed)
{
    return hold(speed) * 0.6;
}

FilmPlan plan(int frames, Speed speed)
{
    return FilmPlan::timeLapse(frames + 1, hold(speed), crossfade(speed), 3.2, 2.6);
}

std::optional<Age> age(const QDateTime &date, const QDate &birthday, const CalendarContext &calendar)
{
    const QDate day = calendar.inZone(date).date();
    if (day < birthday)
        return std::nullopt;
    int total = (day.year() - birthday.year()) * 12 + (day.month() - birthday.month());
    if (day.day() < birthday.day())
        total -= 1;
    const int years = total / 12;
    if (years >= 2)
        return Age{years, std::nullopt};
    return Age{std::nullopt, total};
}

} // namespace ncp::domain::ThroughTheYears
