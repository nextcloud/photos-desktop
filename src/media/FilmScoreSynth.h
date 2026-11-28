// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Plays a film style's score (`domain::FilmScore`, Apple §16.6 FS-2) into sound on this computer: a few simple
// instruments (soft pads, a plucked string, bass, an organ with a tape wobble, drums made of noise and a falling sine) and
// a little room reverb. The loop's end rings over into its start, so it repeats without a seam. Deterministic: every
// device makes the same music for the same style. No recordings are shipped, so there is nothing to license.
// Ported from photos-apple: PhotosMedia/ScoreSynth.swift.

#pragma once

#include "domain/FilmScore.h"

#include <QByteArray>
#include <QString>

#include <vector>

namespace ncp::media::FilmScoreSynth {

inline constexpr double sampleRate = 32'000.0;
/// The format version of the files below: change it when the music changes, so old files are made again.
inline constexpr int version = 1;

struct Stereo
{
    std::vector<float> left;
    std::vector<float> right;
};

/// The score as stereo samples, one loop long.
Stereo render(const domain::FilmScore &score);

/// Where the scores are kept once made (the cache folder: they are made again when it is cleared).
QString defaultFolder();
/// The score's file when it has been made already, else an empty string.
QString existingFile(domain::FilmMood mood, const QString &folder = defaultFolder());
/// The score of a mood as a WAV file (16-bit stereo), made on first use (about a second of work; call it off the GUI
/// thread), empty when it cannot be written.
QString file(domain::FilmMood mood, const QString &folder = defaultFolder());
/// Writes 16-bit stereo PCM as a WAV file.
bool writeWav(const Stereo &samples, double rate, const QString &path);
/// A film's sound track: the score file looped over `duration` (linear resampling to `rate`), faded in over a second
/// and out over `fadeOut` seconds, as 16-bit interleaved stereo.
QByteArray soundtrack(const QString &scoreFile, double duration, int rate, double fadeOut);
/// Reads a 16-bit stereo WAV file written by `writeWav` (for tests and the video export's sound track).
Stereo readWav(const QString &path, double *rate = nullptr);

} // namespace ncp::media::FilmScoreSynth
