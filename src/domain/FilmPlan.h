// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A memory film's timeline (SPEC-2026-11-27 §7.1 → Apple §15.1 MF-1): which picture is on screen when, cut to the
// music's beat or a steady rhythm, with a title first and, for trips, map flights between the stops. Pure timing: the
// player and the video export both render it with `layers(at)`, so they show the same film. Ported from photos-apple:
// PhotosDomain/MemoryFilm.swift.

#pragma once

#include "DateText.h"
#include "FilmCamera.h"
#include "FilmStyle.h"

#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain {

/// The beat a memory film is cut to: the music's tempo and the time of its first beat, or a steady rhythm when no music
/// is chosen or no clear beat was found.
struct FilmRhythm
{
    /// Seconds per beat.
    double beat = 0.8;
    /// The time of a beat (film time; the music starts with the film).
    double phase = 0;
    /// Taken from the music: cuts land on its beats. Otherwise the film cross-fades in a calm steady rhythm.
    bool isMusical = false;

    /// 75 beats a minute, four to a picture: 3.2 s per picture.
    static FilmRhythm steady() { return {0.8, 0, false}; }
    /// Beats per minute.
    double tempo() const { return 60 / beat; }
    /// How long a picture is shown, in beats: 2, 4, 8 or 16, closest to about 3.4 s.
    int beatsPerShot() const { return beatsPerShot(3.4); }
    /// The whole number of beats (2, 4, 8 or 16) closest to `target` seconds: a film style's pacing.
    int beatsPerShot(double target) const;
    /// The first beat at or after `time`.
    double beatAtOrAfter(double time) const;

    bool operator==(const FilmRhythm &) const = default;
};

/// A picture or clip of a memory film.
struct FilmShot
{
    enum class Kind { Photo, LivePhoto, Video };

    qint64 fileId = 0;
    Kind kind = Kind::Photo;
    /// A Live Photo's motion or a video's length (seconds).
    double clip = 0;
    /// Width / height of the picture.
    double aspectRatio = 4.0 / 3;
    /// Unix seconds.
    double date = 0;
    bool isFavorite = false;
    std::optional<GeoPoint> location;
    QString place;

    bool isVideo() const { return kind == Kind::Video; }
    bool operator==(const FilmShot &other) const;
};

/// One part of a film: the title, a picture or clip, a map flight between two stops of a trip, or a card.
struct FilmSegment
{
    enum class Kind {
        /// The title over the cover picture (`FilmPlan::cover`).
        Title,
        /// `FilmPlan::shots[index]`.
        Shot,
        /// A flight over the map from one stop of a trip to the next.
        Flight,
        /// The prepared card at `index` (year in review, through the years).
        Card,
    };

    Kind kind = Kind::Title;
    int index = 0;
    GeoPoint from;
    GeoPoint to;
    QString fromName;
    QString toName;
    double start = 0;
    double duration = 0;
    /// The segment fades in over the previous one for this long (0: a cut on the beat).
    double transition = 0;
    /// Varies the camera move from segment to segment.
    int seed = 0;

    double end() const { return start + duration; }
    bool operator==(const FilmSegment &other) const;
};

/// What is on screen at one moment of a film.
struct FilmLayer
{
    int segment = 0;
    /// 0…1; the incoming segment of a cross-fade is drawn over the outgoing one.
    double opacity = 1;
    /// 0…1 through the segment's time on screen (including the cross-fades at both ends): drives the camera move.
    double progress = 0;
    /// Seconds since the segment started (a clip's playback position).
    double elapsed = 0;
};

class FilmPlan
{
public:
    /// At most this many pictures: a film is a highlight, not the whole memory.
    static constexpr int shotLimit = 60;
    /// A slideshow played as a film keeps up to this many pictures.
    static constexpr int pictureLimit = 200;
    /// Clips play at most this long.
    static constexpr double longestClip = 10.0;
    /// Clips play at least this long (shorter ones play to their end and hold their last frame).
    static constexpr double shortestClip = 2.0;
    /// A Live Photo's motion: about three seconds.
    static constexpr double liveMotion = 3.0;
    /// At most this many map flights in a film.
    static constexpr int flightLimit = 6;
    /// Stops closer than this are not worth a flight.
    static constexpr double flightMinimumKilometres = 30.0;
    /// The film fades in from black and out to black at the end.
    static constexpr double fade = 1.2;

    FilmPlan() = default;

    struct Options
    {
        std::optional<qint64> cover;
        FilmRhythm rhythm = FilmRhythm::steady();
        /// Trips fly over the map between their stops.
        bool flights = false;
        FilmStyle style = FilmStyles::standard;
        /// A slideshow's photos, all of them (up to `pictureLimit`) in the order given, instead of a memory's highlights.
        bool keepsOrder = false;
        CalendarContext calendar;
    };
    /// Builds the film of a memory's pictures (in the order they were taken).
    static FilmPlan memory(const std::vector<FilmShot> &shots, const Options &options);
    static FilmPlan memory(const std::vector<FilmShot> &shots) { return memory(shots, Options{}); }
    /// A film of prepared cards (the year in review): each card about one picture long, cross-faded.
    static FilmPlan cards(int count, FilmRhythm rhythm = FilmRhythm::steady());
    /// A time-lapse of prepared cards (through the years): each card `hold` seconds, dissolving into the next over
    /// `crossfade`; the first (the title) and the last stay longer.
    static FilmPlan timeLapse(int count, double hold, double crossfade, double firstHold, double lastHold);

    /// The pictures of a long memory: favourites first (at most half), then evenly through the rest, in the order taken.
    static std::vector<FilmShot> select(const std::vector<FilmShot> &shots, int limit);

    const std::vector<FilmShot> &shots() const { return m_shots; }
    const std::vector<FilmSegment> &segments() const { return m_segments; }
    const FilmRhythm &rhythm() const { return m_rhythm; }
    FilmStyle style() const { return m_style; }
    /// The picture under the title.
    std::optional<int> cover() const { return m_cover; }
    double duration() const { return m_segments.empty() ? 0 : m_segments.back().end(); }

    // Playback
    /// The segment on screen at `time` (the incoming one during a cross-fade).
    std::optional<int> segmentIndex(double time) const;
    /// The layers to draw at `time`, bottom first: the outgoing segment under a fading-in one, or one segment.
    std::vector<FilmLayer> layers(double time) const;
    /// How bright the film is at `time`: it fades in from black at the start and out to black at the end.
    double brightness(double time) const;
    /// The start of the segment after the one at `time` (Skip), or nothing at the last one.
    std::optional<double> nextStart(double time) const;
    /// Back: the start of the segment on screen, or of the one before when it has just begun (as in a music player).
    double previousStart(double time) const;
    /// The pictures needed soon after `time`, for loading ahead.
    std::vector<int> upcomingShots(double time, double seconds) const;
    /// The shot a segment shows (the cover for the title).
    std::optional<int> shotIndex(const FilmSegment &segment) const;

private:
    FilmLayer layer(int index, double time, double opacity) const;

    std::vector<FilmShot> m_shots;
    std::vector<FilmSegment> m_segments;
    FilmRhythm m_rhythm = FilmRhythm::steady();
    std::optional<int> m_cover;
    FilmStyle m_style = FilmStyles::standard;
};

} // namespace ncp::domain
