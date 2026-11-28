// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/MemoryFilm.swift.

#include "FilmPlan.h"

#include "FilmTravel.h"

#include <QHash>

#include <algorithm>
#include <cmath>
#include <set>

namespace ncp::domain {

namespace {
bool sameLocation(const std::optional<GeoPoint> &a, const std::optional<GeoPoint> &b)
{
    if (a.has_value() != b.has_value())
        return false;
    return !a || (a->latitude == b->latitude && a->longitude == b->longitude);
}
} // namespace

bool FilmShot::operator==(const FilmShot &other) const
{
    return fileId == other.fileId && kind == other.kind && clip == other.clip && aspectRatio == other.aspectRatio
           && date == other.date && isFavorite == other.isFavorite && sameLocation(location, other.location)
           && place == other.place;
}

bool FilmSegment::operator==(const FilmSegment &other) const
{
    return kind == other.kind && index == other.index && sameLocation(from, other.from) && sameLocation(to, other.to)
           && fromName == other.fromName && toName == other.toName && start == other.start && duration == other.duration
           && transition == other.transition && seed == other.seed;
}

int FilmRhythm::beatsPerShot(double target) const
{
    int best = 2;
    for (const int beats : {2, 4, 8, 16}) {
        if (std::abs(double(beats) * beat - target) < std::abs(double(best) * beat - target))
            best = beats;
    }
    return best;
}

double FilmRhythm::beatAtOrAfter(double time) const
{
    if (beat <= 0)
        return time;
    const double count = std::ceil((time - phase) / beat);
    return phase + count * beat;
}

std::vector<FilmShot> FilmPlan::select(const std::vector<FilmShot> &shots, int limit)
{
    std::vector<FilmShot> sorted = shots;
    std::stable_sort(sorted.begin(), sorted.end(), [](const FilmShot &a, const FilmShot &b) { return a.date < b.date; });
    if (int(sorted.size()) <= limit)
        return sorted;
    std::set<size_t> chosen;
    for (size_t i = 0; i < sorted.size() && int(chosen.size()) < limit / 2; ++i) {
        if (sorted[i].isFavorite)
            chosen.insert(i);
    }
    std::vector<size_t> rest;
    for (size_t i = 0; i < sorted.size(); ++i) {
        if (!chosen.contains(i))
            rest.push_back(i);
    }
    const int wanted = limit - int(chosen.size());
    for (int step = 0; step < wanted; ++step)
        chosen.insert(rest[size_t(step) * rest.size() / size_t(wanted)]);
    std::vector<FilmShot> result;
    result.reserve(chosen.size());
    for (const size_t index : chosen)
        result.push_back(sorted[index]);
    return result;
}

namespace {
struct StopRef
{
    int stop = 0;
    GeoPoint centre;
};

/// The stop of each located picture.
QHash<int, StopRef> stopIndexes(const std::vector<FilmShot> &shots)
{
    std::vector<int> located;
    std::vector<TravelRoute::Point> points;
    for (size_t index = 0; index < shots.size(); ++index) {
        if (shots[index].location) {
            located.push_back(int(index));
            points.push_back({*shots[index].location, shots[index].date, shots[index].place});
        }
    }
    QHash<int, StopRef> result;
    const auto stops = TravelRoute::stops(points);
    for (size_t number = 0; number < stops.size(); ++number) {
        for (const int member : stops[number].members)
            result.insert(located[size_t(member)], StopRef{int(number), stops[number].centre});
    }
    return result;
}
} // namespace

FilmPlan FilmPlan::memory(const std::vector<FilmShot> &allShots, const Options &options)
{
    FilmPlan plan;
    plan.m_rhythm = options.rhythm;
    plan.m_style = options.style;
    if (options.keepsOrder)
        plan.m_shots.assign(allShots.begin(), allShots.begin() + std::min<ptrdiff_t>(ptrdiff_t(allShots.size()), pictureLimit));
    else
        plan.m_shots = select(allShots, shotLimit);
    const auto &shots = plan.m_shots;
    if (options.cover) {
        const auto it = std::find_if(shots.begin(), shots.end(), [&](const FilmShot &s) { return s.fileId == *options.cover; });
        if (it != shots.end())
            plan.m_cover = int(it - shots.begin());
    }
    if (!plan.m_cover && !shots.empty())
        plan.m_cover = int(shots.size()) / 2;
    if (shots.empty())
        return plan;

    const FilmRhythm &rhythm = options.rhythm;
    const FilmStyle style = options.style;
    const double beat = rhythm.beat;
    const int shotBeats = rhythm.beatsPerShot(FilmStyles::shotSeconds(style));
    const double crossfade = rhythm.isMusical ? beat * FilmStyles::musicalDissolveBeats(style) : FilmStyles::steadyCrossfade(style);
    // The first cut lands on a beat, after a title that lasts about one and a half pictures.
    double time = rhythm.beatAtOrAfter(double(shotBeats) * beat * 1.5);
    auto &segments = plan.m_segments;
    segments.push_back(FilmSegment{.kind = FilmSegment::Kind::Title, .start = 0, .duration = time});

    const QHash<int, StopRef> stopOf = options.flights ? stopIndexes(shots) : QHash<int, StopRef>();
    int flightsLeft = flightLimit;
    // media-finish: the stop of the last located picture. A picture without a place between two stops (a video: the
    // server reads no GPS from videos) must not swallow the flight between them.
    std::optional<std::pair<StopRef, QString>> lastStop;
    const CalendarContext &calendar = options.calendar;
    for (size_t index = 0; index < shots.size(); ++index) {
        const FilmShot &shot = shots[index];
        const FilmShot *previous = index > 0 ? &shots[index - 1] : nullptr;
        // A new day or a new stop is a new chapter: it dissolves in; within a chapter, music cuts on the beat.
        const bool newChapter = !previous
                                || calendar.startOfDay(calendar.fromSeconds(previous->date))
                                       != calendar.startOfDay(calendar.fromSeconds(shot.date));
        if (flightsLeft > 0 && previous && lastStop && stopOf.contains(int(index))) {
            const StopRef from = lastStop->first;
            const StopRef to = stopOf.value(int(index));
            if (from.stop != to.stop && TravelRoute::distance(from.centre, to.centre) >= flightMinimumKilometres) {
                flightsLeft -= 1;
                const double length = double(shotBeats) * beat;
                segments.push_back(FilmSegment{.kind = FilmSegment::Kind::Flight,
                                               .from = from.centre,
                                               .to = to.centre,
                                               .fromName = lastStop->second,
                                               .toName = shot.place,
                                               .start = time,
                                               .duration = length,
                                               .transition = crossfade,
                                               .seed = int(segments.size())});
                time += length;
            }
        }
        if (stopOf.contains(int(index)))
            lastStop = std::pair(stopOf.value(int(index)), shot.place);
        int beats = shotBeats;
        const int factor = FilmStyles::favouriteFactor(style);
        if (shot.isFavorite && factor > 1 && double(beats * factor) * beat <= FilmStyles::longestFavourite(style))
            beats *= factor;
        double length = double(beats) * beat;
        switch (shot.kind) {
        case FilmShot::Kind::Video: {
            // The clip's length, in whole beats, between the shortest and longest clip.
            const double wanted = std::min(std::max(shot.clip, shortestClip), longestClip);
            length = std::max(beat, std::floor(wanted / beat) * beat);
            break;
        }
        case FilmShot::Kind::LivePhoto: length = std::max(length, std::ceil(shot.clip / beat) * beat + beat); break;
        case FilmShot::Kind::Photo: break;
        }
        const bool dissolves = !rhythm.isMusical || newChapter || index == 0 || !FilmStyles::cutsWithinChapter(style);
        segments.push_back(FilmSegment{.kind = FilmSegment::Kind::Shot,
                                       .index = int(index),
                                       .start = time,
                                       .duration = length,
                                       .transition = dissolves ? crossfade : 0,
                                       .seed = int(index)});
        time += length;
    }
    // The last picture stays a little longer while the film fades out.
    segments.back().duration += fade;
    return plan;
}

FilmPlan FilmPlan::cards(int count, FilmRhythm rhythm)
{
    FilmPlan plan;
    plan.m_rhythm = rhythm;
    const double length = double(rhythm.beatsPerShot()) * rhythm.beat;
    const double crossfade = rhythm.isMusical ? rhythm.beat : 0.8;
    double time = 0;
    for (int index = 0; index < count; ++index) {
        plan.m_segments.push_back(FilmSegment{.kind = FilmSegment::Kind::Card,
                                              .index = index,
                                              .start = time,
                                              .duration = length,
                                              .transition = index == 0 ? 0 : crossfade,
                                              .seed = index});
        time += length;
    }
    if (!plan.m_segments.empty())
        plan.m_segments.back().duration += fade;
    return plan;
}

FilmPlan FilmPlan::timeLapse(int count, double hold, double crossfade, double firstHold, double lastHold)
{
    FilmPlan plan;
    plan.m_rhythm = FilmRhythm{hold, 0, false};
    double time = 0;
    for (int index = 0; index < count; ++index) {
        const double length = index == 0 ? firstHold : index == count - 1 ? lastHold : hold;
        const double transition = index == 0 ? 0 : index == 1 ? std::max(crossfade, 0.8) : crossfade;
        plan.m_segments.push_back(FilmSegment{.kind = FilmSegment::Kind::Card,
                                              .index = index,
                                              .start = time,
                                              .duration = length,
                                              .transition = transition,
                                              .seed = index});
        time += length;
    }
    if (!plan.m_segments.empty())
        plan.m_segments.back().duration += fade;
    return plan;
}

std::optional<int> FilmPlan::segmentIndex(double time) const
{
    if (m_segments.empty())
        return std::nullopt;
    if (time <= 0)
        return 0;
    for (int index = int(m_segments.size()) - 1; index >= 0; --index) {
        if (m_segments[size_t(index)].start <= time)
            return index;
    }
    return 0;
}

std::vector<FilmLayer> FilmPlan::layers(double time) const
{
    const auto found = segmentIndex(time);
    if (!found)
        return {};
    const int index = *found;
    const FilmSegment &current = m_segments[size_t(index)];
    const double intoTransition = time - current.start;
    if (index > 0 && current.transition > 0 && intoTransition < current.transition)
        return {layer(index - 1, time, 1), layer(index, time, std::max(0.0, intoTransition / current.transition))};
    return {layer(index, time, 1)};
}

double FilmPlan::brightness(double time) const
{
    const double total = duration();
    if (total <= 0)
        return 0;
    const double fadeIn = std::clamp(time / 0.6, 0.0, 1.0);
    const double fadeOut = std::clamp((total - time) / fade, 0.0, 1.0);
    return std::min(fadeIn, fadeOut);
}

FilmLayer FilmPlan::layer(int index, double time, double opacity) const
{
    const FilmSegment &segment = m_segments[size_t(index)];
    // On screen from its start to the end of the next segment's cross-fade.
    const double next = size_t(index + 1) < m_segments.size() ? m_segments[size_t(index + 1)].transition : 0;
    const double visible = segment.duration + next;
    const double elapsed = time - segment.start;
    return {index, opacity, visible > 0 ? std::clamp(elapsed / visible, 0.0, 1.0) : 0, elapsed};
}

std::optional<double> FilmPlan::nextStart(double time) const
{
    const auto index = segmentIndex(time);
    if (!index || size_t(*index + 1) >= m_segments.size())
        return std::nullopt;
    return m_segments[size_t(*index + 1)].start;
}

double FilmPlan::previousStart(double time) const
{
    const auto index = segmentIndex(time);
    if (!index)
        return 0;
    if (time - m_segments[size_t(*index)].start > 1 || *index == 0)
        return m_segments[size_t(*index)].start;
    return m_segments[size_t(*index - 1)].start;
}

std::vector<int> FilmPlan::upcomingShots(double time, double seconds) const
{
    std::vector<int> result;
    for (const auto &segment : m_segments) {
        if (segment.end() < time || segment.start > time + seconds)
            continue;
        if (segment.kind == FilmSegment::Kind::Shot)
            result.push_back(segment.index);
        else if (segment.kind == FilmSegment::Kind::Title && m_cover)
            result.push_back(*m_cover);
    }
    return result;
}

std::optional<int> FilmPlan::shotIndex(const FilmSegment &segment) const
{
    switch (segment.kind) {
    case FilmSegment::Kind::Shot: return segment.index;
    case FilmSegment::Kind::Title: return m_cover;
    default: return std::nullopt;
    }
}

} // namespace ncp::domain
