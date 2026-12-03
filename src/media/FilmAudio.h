// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// media-finish: the sound of memory films (SPEC-2026-11-27 §7.1 → Apple §15.1, §16.6) besides the synthesised scores:
// the user's own music (decoded for the beat detection and for the video export) and the videos' own sound in exports
// of films without music. Decoding goes through Qt Multimedia's QAudioDecoder (FFmpeg on Windows and Linux,
// AVFoundation on the Mac) in a local event loop of the calling worker thread; the mixing is plain arithmetic
// (unit-tested). As the Apple app: music OR the clips' own sound — the clips are not mixed under music (MemoryFilmModel
// mutes videos while music plays; FilmExporter.writeAudio uses the clips' sound only without music), faded in over a
// second and out over at most 2.5 s. Ported in spirit from photos-apple: PhotosMedia/AudioRhythm.swift,
// PhotosMedia/FilmExporter.swift (writeAudio).

#pragma once

#include <QByteArray>
#include <QString>

#include <vector>

namespace ncp::media::FilmAudio {

/// Interleaved float samples (−1…1).
struct Pcm
{
    std::vector<float> samples;
    int rate = 0;
    int channels = 0;

    qsizetype frames() const { return channels > 0 ? qsizetype(samples.size()) / channels : 0; }
    double seconds() const { return rate > 0 ? double(frames()) / rate : 0; }
    bool isEmpty() const { return samples.empty(); }
};

inline constexpr double fadeIn = 1.0;
/// The fade at the end: 2.5 s, or a third of a short film.
double fadeOut(double duration);

/// The sound of a file (music, or a video's sound track) as `channels` (1 or 2) at `rate`, at most `maxSeconds` from
/// its start (0: all). Blocking, for worker threads. Empty when the file has no sound that can be decoded.
Pcm decode(const QString &path, int rate, int channels, double maxSeconds = 0, QString *error = nullptr);

// MARK: Pure parts

/// Linear resampling and channel mapping (mono ↔ stereo by copying / averaging).
Pcm convert(const Pcm &input, int rate, int channels);
/// `music` (stereo) repeated until `duration` seconds are filled.
std::vector<float> loop(const Pcm &music, double duration);
/// Adds `clip` (stereo, the mix's rate) into the stereo `mix` at `start` for at most `length` seconds.
void place(std::vector<float> &mix, int rate, const Pcm &clip, double start, double length);
/// Fades the stereo mix in and out and turns it into 16-bit interleaved stereo (clipped at full scale).
QByteArray toInt16(const std::vector<float> &mix, int rate, double fadeInSeconds, double fadeOutSeconds);

} // namespace ncp::media::FilmAudio
