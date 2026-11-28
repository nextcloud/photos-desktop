// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/BeatDetection.swift.

#include "FilmBeat.h"

#include <QHash>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace ncp::domain::BeatDetection {

std::optional<FilmRhythm> rhythm(const std::vector<float> &samples, double sampleRate)
{
    const std::vector<double> envelope = onsetEnvelope(samples);
    const double rate = sampleRate / double(window);
    if (double(envelope.size()) <= rate * 4)
        return std::nullopt;
    const auto coarse = period(envelope, rate);
    if (!coarse)
        return std::nullopt;
    // A beat grid that is a little too slow or fast drifts off the music within a minute: the period is refined together
    // with the offset, by how many onsets the whole grid hits.
    double bestPeriod = *coarse;
    double bestOffset = 0;
    double bestScore = -1;
    for (int step = -30; step <= 30; ++step) {
        const double candidate = *coarse * (1 + double(step) * 0.001);
        const Phase fit = phase(envelope, candidate);
        if (fit.score > bestScore) {
            bestPeriod = candidate;
            bestOffset = fit.offset;
            bestScore = fit.score;
        }
    }
    return FilmRhythm{bestPeriod / rate, bestOffset / rate, true};
}

std::vector<double> onsetEnvelope(const std::vector<float> &samples)
{
    const size_t count = samples.size() / window;
    if (count <= 2)
        return {};
    std::vector<double> energies(count, 0);
    float previous = 0;
    for (size_t index = 0; index < count; ++index) {
        double sum = 0;
        const size_t base = index * window;
        for (size_t offset = 0; offset < size_t(window); ++offset) {
            const float sample = samples[base + offset];
            // A first difference (pre-emphasis) brings out attacks over sustained low notes.
            const double emphasised = double(sample - 0.97f * previous);
            previous = sample;
            sum += emphasised * emphasised;
        }
        energies[index] = std::log(1e-9 + sum / double(window));
    }
    std::vector<double> flux(count, 0);
    for (size_t index = 1; index < count; ++index)
        flux[index] = std::max(0.0, energies[index] - energies[index - 1]);
    // Subtract the average of the surrounding half second, so only sudden rises remain.
    const size_t half = 10;
    std::vector<double> result(count, 0);
    double running = std::accumulate(flux.begin(), flux.begin() + ptrdiff_t(std::min(count, half + 1)), 0.0);
    size_t lower = 0;
    size_t upper = std::min(count - 1, half);
    for (size_t index = 0; index < count; ++index) {
        const size_t wantedUpper = std::min(count - 1, index + half);
        while (upper < wantedUpper) {
            upper += 1;
            running += flux[upper];
        }
        const size_t wantedLower = index > half ? index - half : 0;
        while (lower < wantedLower) {
            running -= flux[lower];
            lower += 1;
        }
        result[index] = std::max(0.0, flux[index] - running / double(upper - lower + 1));
    }
    return result;
}

std::optional<double> period(const std::vector<double> &envelope, double rate)
{
    const int shortest = int(std::floor(60 / fastestTempo * rate));
    const int longest = int(std::ceil(60 / slowestTempo * rate));
    if (!(size_t(longest * 2) < envelope.size()) || shortest <= 1)
        return std::nullopt;
    // Correlation coefficients of the envelope with itself shifted (0: unrelated, 1: the same).
    const double mean = std::accumulate(envelope.begin(), envelope.end(), 0.0) / double(envelope.size());
    std::vector<double> centred(envelope.size());
    std::transform(envelope.begin(), envelope.end(), centred.begin(), [mean](double v) { return v - mean; });
    double variance = 0;
    for (const double v : centred)
        variance += v * v;
    variance /= double(centred.size());
    if (!(variance > 0))
        return std::nullopt;
    auto correlation = [&](int lag) {
        double sum = 0;
        for (size_t index = 0; index + size_t(lag) < centred.size(); ++index)
            sum += centred[index] * centred[index + size_t(lag)];
        return sum / double(centred.size() - size_t(lag)) / variance;
    };
    QHash<int, double> byLag;
    for (int lag = shortest; lag <= longest * 2; ++lag)
        byLag.insert(lag, correlation(lag));
    int bestLag = -1;
    double bestScore = -std::numeric_limits<double>::infinity();
    for (int lag = shortest; lag <= longest; ++lag) {
        const double tempo = 60 * rate / double(lag);
        // A log-normal preference around 120 BPM, and the double period must agree (a real beat repeats).
        const double preference = std::exp(-0.5 * std::pow(std::log2(tempo / 120) / 1.0, 2));
        const double score = (byLag.value(lag) + 0.5 * byLag.value(lag * 2, 0)) * preference;
        if (score > bestScore) {
            bestScore = score;
            bestLag = lag;
        }
    }
    if (bestLag < 0 || byLag.value(bestLag) < minimumCorrelation)
        return std::nullopt;
    // Parabolic interpolation between the neighbouring lags for a period finer than one window.
    if (!byLag.contains(bestLag - 1) || !byLag.contains(bestLag + 1))
        return double(bestLag);
    const double left = byLag.value(bestLag - 1);
    const double right = byLag.value(bestLag + 1);
    const double centre = byLag.value(bestLag);
    const double denominator = left - 2 * centre + right;
    const double shift = denominator == 0 ? 0 : 0.5 * (left - right) / denominator;
    return double(bestLag) + std::clamp(shift, -0.5, 0.5);
}

Phase phase(const std::vector<double> &envelope, double period)
{
    constexpr int steps = 4;
    Phase best;
    const int last = int(envelope.size()) - 1;
    for (int candidate = 0; candidate < int(period * steps); ++candidate) {
        const double offset = double(candidate) / steps;
        double score = 0;
        int hits = 0;
        double position = offset;
        while (position < double(last)) {
            // The strongest onset within half a window of the grid line.
            const int nearest = int(std::round(position));
            score += std::max({envelope[size_t(nearest)], envelope[size_t(std::max(0, nearest - 1))] * 0.5,
                               envelope[size_t(std::min(last, nearest + 1))] * 0.5});
            hits += 1;
            position += period;
        }
        const double mean = hits > 0 ? score / hits : 0;
        if (mean > best.score)
            best = {offset, mean};
    }
    return best;
}

} // namespace ncp::domain::BeatDetection
