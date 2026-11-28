// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The music of a film style (Apple §16.6 FS-2), composed by this code: the app ships no recordings (they would need
// licences), so each style has a short piece in its own mood and tempo that loops seamlessly. Its tempo is known, so
// the film is cut to its beat exactly. `media::FilmScoreSynth` plays the notes into sound.
// Ported from photos-apple: PhotosDomain/FilmScore.swift.

#pragma once

#include "FilmPlan.h"
#include "FilmStyle.h"

#include <vector>

namespace ncp::domain {

struct FilmScore
{
    enum class Instrument {
        /// Soft sustained chord tones.
        Pad,
        /// A plucked string (Karplus–Strong).
        Pluck,
        Bass,
        /// A drawbar-organ tone with a slow wobble.
        Organ,
        Kick,
        Hat,
        Shaker,
    };

    struct Note
    {
        /// Seconds from the start of the loop.
        double start = 0;
        double length = 0;
        /// MIDI note number (60 = middle C); ignored for drums.
        int pitch = 0;
        /// 0…1.
        double velocity = 0;
        Instrument instrument = Instrument::Pad;
        bool operator==(const Note &) const = default;
    };

    FilmMood mood = FilmMood::Cinematic;
    /// Beats per minute.
    double tempo = 70;
    /// Bars of four beats in one loop.
    int bars = 16;
    std::vector<Note> notes;

    /// The score of a mood: 16 bars (8 for the slow ambient one) that end where they begin, so the loop is seamless.
    explicit FilmScore(FilmMood mood);

    double beat() const { return 60 / tempo; }
    /// The loop's length in seconds.
    double length() const { return double(bars * 4) * beat(); }
    /// The film's rhythm: the score's beat, its first beat at the start.
    FilmRhythm rhythm() const { return {beat(), 0, true}; }

    /// The tempo of a mood.
    static double tempoOf(FilmMood mood);
    /// MIDI note number to frequency (A4 = 440 Hz).
    static double frequency(int pitch);
    /// The stored name of a mood ("cinematic", "upbeat", "nostalgic", "homeMovie", "ambient").
    static QString moodName(FilmMood mood);

    bool operator==(const FilmScore &) const = default;
};

} // namespace ncp::domain
