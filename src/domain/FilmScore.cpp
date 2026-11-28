// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/FilmScore.swift.

#include "FilmScore.h"

#include <array>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {
/// A chord as MIDI notes (root position, close voicing).
struct Chord
{
    int root = 0;
    bool minor = false;
    std::array<int, 3> tones() const { return {root, root + (minor ? 3 : 4), root + 7}; }
};

/// The chords of a mood, one per bar, repeated through the loop.
std::array<Chord, 4> progression(FilmMood mood)
{
    switch (mood) {
    // I – V – vi – IV in D.
    case FilmMood::Cinematic: return {{{62, false}, {57, false}, {59, true}, {55, false}}};
    // I – vi – IV – V in A.
    case FilmMood::Upbeat: return {{{57, false}, {54, true}, {62, false}, {64, false}}};
    // i – VI – III – VII in A minor.
    case FilmMood::Nostalgic: return {{{57, true}, {53, false}, {60, false}, {55, false}}};
    // I – iii – IV – IV in F.
    case FilmMood::HomeMovie: return {{{53, false}, {57, true}, {58, false}, {58, false}}};
    // Imaj – IV in E, two bars each.
    case FilmMood::Ambient: return {{{52, false}, {52, false}, {57, false}, {57, false}}};
    }
    return {};
}
} // namespace

double FilmScore::tempoOf(FilmMood mood)
{
    switch (mood) {
    case FilmMood::Cinematic: return 70;
    case FilmMood::Upbeat: return 120;
    case FilmMood::Nostalgic: return 66;
    case FilmMood::HomeMovie: return 96;
    case FilmMood::Ambient: return 54;
    }
    return 70;
}

double FilmScore::frequency(int pitch)
{
    return 440 * std::pow(2.0, double(pitch - 69) / 12);
}

QString FilmScore::moodName(FilmMood mood)
{
    switch (mood) {
    case FilmMood::Cinematic: return u"cinematic"_s;
    case FilmMood::Upbeat: return u"upbeat"_s;
    case FilmMood::Nostalgic: return u"nostalgic"_s;
    case FilmMood::HomeMovie: return u"homeMovie"_s;
    case FilmMood::Ambient: return u"ambient"_s;
    }
    return u"cinematic"_s;
}

FilmScore::FilmScore(FilmMood mood_)
    : mood(mood_)
    , tempo(tempoOf(mood_))
    , bars(mood_ == FilmMood::Ambient ? 8 : 16)
{
    const double beat = 60 / tempo;
    const auto chords = progression(mood);
    auto add = [this](double start, double length, int pitch, double velocity, Instrument instrument) {
        notes.push_back(Note{start, length, pitch, velocity, instrument});
    };
    for (int bar = 0; bar < bars; ++bar) {
        const Chord chord = chords[size_t(bar) % chords.size()];
        const auto tones = chord.tones();
        const double barStart = double(bar * 4) * beat;
        // The second half of the loop is a little fuller than the first.
        const bool lift = bar >= bars / 2;
        switch (mood) {
        case FilmMood::Cinematic: {
            for (const int tone : tones)
                add(barStart, 4 * beat, tone - 12, 0.32, Instrument::Pad);
            constexpr std::array<int, 8> pattern{0, 1, 2, 1, 0, 2, 1, 2};
            for (int step = 0; step < 8; ++step) {
                const int tone = tones[size_t(pattern[size_t(step)])] + (step == 4 && lift ? 12 : 0);
                add(barStart + double(step) * beat / 2, beat, tone + 12, step % 2 == 0 ? 0.55 : 0.4, Instrument::Pluck);
            }
            add(barStart, 4 * beat, chord.root - 24, 0.4, Instrument::Bass);
            break;
        }
        case FilmMood::Upbeat: {
            for (int step = 0; step < 4; ++step) {
                add(barStart + double(step) * beat, beat / 2, 36, 0.9, Instrument::Kick);
                add(barStart + (double(step) + 0.5) * beat, beat / 4, 0, step % 2 == 1 ? 0.55 : 0.4, Instrument::Hat);
                if (lift)
                    add(barStart + (double(step) + 0.25) * beat, beat / 8, 0, 0.18, Instrument::Hat);
                add(barStart + double(step) * beat, beat * 0.9, chord.root - 24 + (step == 3 ? 7 : 0), 0.6, Instrument::Bass);
            }
            constexpr std::array<double, 4> offsets{0.0, 1.5, 2.5, 3.0};
            for (size_t step = 0; step < offsets.size(); ++step) {
                for (const int tone : tones)
                    add(barStart + offsets[step] * beat, beat / 2, tone + 12, step == 0 ? 0.42 : 0.32, Instrument::Pluck);
            }
            break;
        }
        case FilmMood::Nostalgic: {
            for (const int tone : tones)
                add(barStart, 4 * beat, tone - 12, 0.26, Instrument::Pad);
            // A slow melody: chord tones on beats one and three, a passing note on four.
            const std::array<int, 3> melody{tones[2] + 12, tones[1] + 12, tones[0] + 14};
            add(barStart, 2 * beat, melody[0], 0.55, Instrument::Pluck);
            add(barStart + 2 * beat, 1.5 * beat, melody[1], 0.45, Instrument::Pluck);
            if (lift || bar % 2 == 1)
                add(barStart + 3.5 * beat, beat / 2, melody[2], 0.35, Instrument::Pluck);
            add(barStart, 4 * beat, chord.root - 24, 0.3, Instrument::Bass);
            break;
        }
        case FilmMood::HomeMovie: {
            for (const int beatIndex : {0, 2}) {
                for (const int tone : tones)
                    add(barStart + double(beatIndex) * beat, 1.8 * beat, tone, 0.3, Instrument::Organ);
            }
            for (int step = 0; step < 8; ++step)
                add(barStart + double(step) * beat / 2, beat / 4, 0, step % 2 == 0 ? 0.32 : 0.2, Instrument::Shaker);
            add(barStart, beat * 1.5, chord.root - 24, 0.5, Instrument::Bass);
            add(barStart + 2 * beat, beat * 1.5, chord.root - 17, 0.45, Instrument::Bass);
            if (lift)
                add(barStart + 3 * beat, beat, tones[2] + 12, 0.3, Instrument::Pluck);
            break;
        }
        case FilmMood::Ambient: {
            if (bar % 2 == 0) {
                for (const int tone : {tones[0], tones[1], tones[2], chord.root + 11})
                    add(barStart, 8 * beat, tone - 12, 0.28, Instrument::Pad);
                add(barStart, 8 * beat, chord.root - 24, 0.25, Instrument::Bass);
            }
            if (lift && bar % 2 == 1)
                add(barStart + beat, 2 * beat, tones[2] + 12, 0.22, Instrument::Pluck);
            break;
        }
        }
    }
}

} // namespace ncp::domain
