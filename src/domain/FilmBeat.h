// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Finds the tempo and the beat of music (Apple §15.1), so a memory film can cut on the beat of the user's own music:
// the music's loudness in short windows, how sharply it rises (onsets), the period at which these onsets repeat best
// (autocorrelation, with a mild preference for moderate tempos), and the offset at which a grid of that period hits the
// most onsets. Music without a clear beat gives nothing: the film keeps its steady rhythm.
// Ported from photos-apple: PhotosDomain/BeatDetection.swift.

#pragma once

#include "FilmPlan.h"

#include <optional>
#include <vector>

namespace ncp::domain::BeatDetection {

/// Samples per analysis window. At the 11 025 Hz the media layer decodes to, about 23 ms.
constexpr int window = 256;
constexpr double slowestTempo = 60.0;
constexpr double fastestTempo = 190.0;
/// The onsets must repeat at the beat this clearly (correlation coefficient) to count.
constexpr double minimumCorrelation = 0.2;
/// memory-perf: onsets between the beats at least this strong (relative to the beats') make the double tempo.
constexpr double octaveStrength = 0.8;
/// The rate the audio is decoded at for the analysis, and how much of it.
constexpr double analysisSampleRate = 11'025.0;
constexpr double analysedSeconds = 150.0;

/// The rhythm of mono samples, or nothing without a clear beat.
std::optional<FilmRhythm> rhythm(const std::vector<float> &samples, double sampleRate);
/// How sharply the loudness rises at each window: the positive change of log energy, minus its local average.
std::vector<double> onsetEnvelope(const std::vector<float> &samples);
/// The beat period in windows (fractional), or nothing when no period stands out.
std::optional<double> period(const std::vector<double> &envelope, double rate);
struct Phase
{
    double offset = 0;
    double score = -1;
};
/// The offset (windows) of the beat grid that hits the strongest onsets, and how strongly.
Phase phase(const std::vector<double> &envelope, double period);
/// The mean onset strength on a grid of `period` from `offset` (windows).
double gridStrength(const std::vector<double> &envelope, double period, double offset);

} // namespace ncp::domain::BeatDetection
