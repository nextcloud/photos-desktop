// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosMedia/ScoreSynth.swift.

#include "FilmScoreSynth.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

using namespace Qt::StringLiterals;

namespace ncp::media::FilmScoreSynth {

namespace {

using domain::FilmScore;
using Instrument = FilmScore::Instrument;
constexpr double twoPi = 2 * std::numbers::pi;

/// A small deterministic noise source (SplitMix64).
struct Noise
{
    std::uint64_t state;
    double next()
    {
        state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z = z ^ (z >> 31);
        return double(z >> 11) / double(std::uint64_t(1) << 53);
    }
};

float wetness(domain::FilmMood mood)
{
    switch (mood) {
    case domain::FilmMood::Ambient: return 0.5f;
    case domain::FilmMood::Nostalgic: return 0.38f;
    case domain::FilmMood::Cinematic: return 0.32f;
    case domain::FilmMood::HomeMovie: return 0.2f;
    case domain::FilmMood::Upbeat: return 0.14f;
    }
    return 0.3f;
}

/// An envelope: attack, then sustain until `length`, then release; 0 outside.
inline double envelope(double t, double length, double attack, double release)
{
    if (t < 0)
        return 0;
    if (t < attack)
        return t / attack;
    if (t < length)
        return 1;
    const double after = t - length;
    return after < release ? 1 - after / release : 0;
}

/// A band-limited sawtooth-like wave (first harmonics, softly falling): warm, never harsh.
const std::vector<float> &warmTable()
{
    static const std::vector<float> table = [] {
        constexpr int size = 2048;
        std::vector<float> values(size);
        for (int index = 0; index < size; ++index) {
            const double phase = double(index) / size * twoPi;
            double value = 0;
            for (int harmonic = 1; harmonic <= 7; ++harmonic)
                value += std::sin(phase * harmonic) / double(harmonic * harmonic) * (harmonic == 1 ? 1 : 1.6);
            values[size_t(index)] = float(value * 0.7);
        }
        return values;
    }();
    return table;
}

using Buffer = std::vector<float>;

void pad(const FilmScore::Note &note, int64_t start, Buffer &out)
{
    const double rate = sampleRate;
    const double attack = std::min(1.2, note.length * 0.35);
    const double release = 1.6;
    const auto count = int64_t((note.length + release) * rate);
    const double base = FilmScore::frequency(note.pitch);
    const auto &table = warmTable();
    const double size = double(table.size());
    // Three slightly detuned voices: a slow chorus.
    for (const double detune : {-0.004, 0.0, 0.0045}) {
        const double step = base * (1 + detune) / rate * size;
        double phase = std::fmod(std::abs(detune) * 997, size);
        double filtered = 0;
        const double gain = note.velocity * 0.07;
        for (int64_t index = 0; index < count; ++index) {
            const int64_t target = start + index;
            if (target >= int64_t(out.size()))
                break;
            const double sample = table[size_t(int(phase) & 2047)];
            phase += step;
            if (phase >= size)
                phase -= size;
            // One-pole low-pass: a soft, dark pad.
            filtered += (sample - filtered) * 0.18;
            const double t = double(index) / rate;
            out[size_t(target)] += float(filtered * gain * envelope(t, note.length, attack, release));
        }
    }
}

/// A plucked string (Karplus–Strong): a burst of noise in a delay line as long as one period, softened on every pass.
void pluck(const FilmScore::Note &note, int64_t start, Buffer &out, Noise &random)
{
    const double rate = sampleRate;
    const int period = std::max(2, int(std::round(rate / FilmScore::frequency(note.pitch))));
    std::vector<float> line(static_cast<size_t>(period));
    for (auto &value : line)
        value = float(random.next() * 2 - 1);
    // Softer attack: the burst is smoothed first.
    for (size_t index = 1; index < line.size(); ++index)
        line[index] = (line[index] + line[index - 1]) * 0.5f;
    const double ring = std::min(note.length + 1.6, 3.5);
    const auto count = int64_t(ring * rate);
    const auto gain = float(note.velocity * 0.32);
    int position = 0;
    for (int64_t index = 0; index < count; ++index) {
        const int64_t target = start + index;
        if (target >= int64_t(out.size()))
            break;
        const int next = (position + 1) % period;
        const float value = line[size_t(position)];
        line[size_t(position)] = (value + line[size_t(next)]) * 0.4985f;
        position = next;
        // Fades out over the last 0.3 s.
        const double left = double(count - index) / rate;
        out[size_t(target)] += value * gain * float(std::min(1.0, left / 0.3));
    }
}

void bass(const FilmScore::Note &note, int64_t start, Buffer &out)
{
    const double rate = sampleRate;
    const double frequency = FilmScore::frequency(note.pitch);
    const auto count = int64_t((note.length + 0.25) * rate);
    const double gain = note.velocity * 0.3;
    for (int64_t index = 0; index < count; ++index) {
        const int64_t target = start + index;
        if (target >= int64_t(out.size()))
            break;
        const double t = double(index) / rate;
        const double phase = twoPi * frequency * t;
        const double tone = std::sin(phase) + 0.25 * std::sin(2 * phase);
        const double decay = 0.75 + 0.25 * std::exp(-t * 6);
        out[size_t(target)] += float(tone * gain * decay * envelope(t, note.length, 0.012, 0.2));
    }
}

/// Drawbar organ with vibrato and a slow tape wobble.
void organ(const FilmScore::Note &note, int64_t start, Buffer &out)
{
    const double rate = sampleRate;
    const double frequency = FilmScore::frequency(note.pitch);
    const auto count = int64_t((note.length + 0.15) * rate);
    const double gain = note.velocity * 0.1;
    double phase = 0;
    for (int64_t index = 0; index < count; ++index) {
        const int64_t target = start + index;
        if (target >= int64_t(out.size()))
            break;
        // Film time, so the wobble runs on across notes.
        const double time = double(target) / rate;
        const double wobble = 1 + 0.003 * std::sin(twoPi * 5.2 * time) + 0.005 * std::sin(twoPi * 0.45 * time);
        phase += twoPi * frequency * wobble / rate;
        const double tone = 0.6 * std::sin(phase) + 0.3 * std::sin(2 * phase) + 0.15 * std::sin(3 * phase) + 0.08 * std::sin(4 * phase);
        const double t = double(index) / rate;
        out[size_t(target)] += float(tone * gain * envelope(t, note.length, 0.03, 0.12));
    }
}

void kick(const FilmScore::Note &note, int64_t start, Buffer &out)
{
    const double rate = sampleRate;
    const auto count = int64_t(0.45 * rate);
    double phase = 0;
    for (int64_t index = 0; index < count; ++index) {
        const int64_t target = start + index;
        if (target >= int64_t(out.size()))
            break;
        const double t = double(index) / rate;
        phase += twoPi * (48 + 95 * std::exp(-t / 0.035)) / rate;
        out[size_t(target)] += float(std::sin(phase) * std::exp(-t / 0.16) * note.velocity * 0.55);
    }
}

/// Hi-hat and shaker: high-passed noise with a short decay (the shaker swells in a little).
void noiseHit(const FilmScore::Note &note, int64_t start, Buffer &out, Noise &random)
{
    const double rate = sampleRate;
    const bool shaker = note.instrument == Instrument::Shaker;
    const double decay = shaker ? 0.05 : 0.028;
    const auto count = int64_t(decay * 6 * rate);
    double previous = 0;
    for (int64_t index = 0; index < count; ++index) {
        const int64_t target = start + index;
        if (target >= int64_t(out.size()))
            break;
        const double t = double(index) / rate;
        const double white = random.next() * 2 - 1;
        const double high = white - previous;
        previous = white;
        const double swell = shaker ? std::min(1.0, t / 0.008) : 1;
        out[size_t(target)] += float(high * std::exp(-t / decay) * swell * note.velocity * (shaker ? 0.09 : 0.12));
    }
}

void lowPass(Buffer &samples, double cutoff)
{
    const auto alpha = float(1 - std::exp(-twoPi * cutoff / sampleRate));
    float state = 0;
    for (auto &sample : samples) {
        state += (sample - state) * alpha;
        sample = state;
    }
}

/// A small room (Freeverb-like: parallel combs, then all-passes), slightly different left and right.
Stereo reverb(const Buffer &dry, float wet)
{
    auto channel = [&](int spread) {
        const double scale = sampleRate / 44'100;
        Buffer output(dry.size(), 0);
        for (const int base : {1116, 1188, 1277, 1356}) {
            const auto length = size_t(std::max(1, int(double(base + spread) * scale)));
            Buffer line(length, 0);
            size_t position = 0;
            float damped = 0;
            for (size_t index = 0; index < dry.size(); ++index) {
                const float delayed = line[position];
                damped = delayed * 0.7f + damped * 0.3f;
                line[position] = dry[index] * 0.015f + damped * 0.84f;
                output[index] += delayed;
                if (++position == length)
                    position = 0;
            }
        }
        for (const int base : {556, 441}) {
            const auto length = size_t(std::max(1, int(double(base + spread) * scale)));
            Buffer line(length, 0);
            size_t position = 0;
            for (auto &value : output) {
                const float delayed = line[position];
                const float input = value;
                line[position] = input + delayed * 0.5f;
                value = delayed - input;
                if (++position == length)
                    position = 0;
            }
        }
        return output;
    };
    const Buffer left = channel(0);
    const Buffer right = channel(23);
    const float dryGain = 1 - wet * 0.5f;
    Stereo mixed{Buffer(dry.size()), Buffer(dry.size())};
    for (size_t index = 0; index < dry.size(); ++index) {
        mixed.left[index] = dry[index] * dryGain + left[index] * wet * 4;
        mixed.right[index] = dry[index] * dryGain + right[index] * wet * 4;
    }
    return mixed;
}

/// Soft saturation, then the loudest moment at −2 dB.
void master(Stereo &stereo)
{
    float peak = 0;
    for (size_t index = 0; index < stereo.left.size(); ++index) {
        stereo.left[index] = std::tanh(stereo.left[index] * 1.2f);
        stereo.right[index] = std::tanh(stereo.right[index] * 1.2f);
        peak = std::max({peak, std::abs(stereo.left[index]), std::abs(stereo.right[index])});
    }
    if (peak <= 0)
        return;
    const float gain = 0.79f / peak;
    for (size_t index = 0; index < stereo.left.size(); ++index) {
        stereo.left[index] *= gain;
        stereo.right[index] *= gain;
    }
}

QString fileName(domain::FilmMood mood)
{
    return FilmScore::moodName(mood) + u"-v"_s + QString::number(version) + u".wav"_s;
}

} // namespace

Stereo render(const FilmScore &score)
{
    const double rate = sampleRate;
    const auto loop = size_t(std::llround(score.length() * rate));
    const auto tail = size_t(4 * rate);
    Buffer dry(loop + tail, 0);
    std::uint32_t seed = 7;
    for (const QChar c : FilmScore::moodName(score.mood))
        seed = seed * 31 + c.unicode();
    Noise random{seed};
    for (const auto &note : score.notes) {
        const auto start = int64_t(note.start * rate);
        switch (note.instrument) {
        case Instrument::Pad: pad(note, start, dry); break;
        case Instrument::Pluck: pluck(note, start, dry, random); break;
        case Instrument::Bass: bass(note, start, dry); break;
        case Instrument::Organ: organ(note, start, dry); break;
        case Instrument::Kick: kick(note, start, dry); break;
        case Instrument::Hat:
        case Instrument::Shaker: noiseHit(note, start, dry, random); break;
        }
    }
    if (score.mood == domain::FilmMood::HomeMovie)
        lowPass(dry, 4200);
    Stereo stereo = reverb(dry, wetness(score.mood));
    // The loop's end rings over into its start.
    for (size_t index = 0; index < tail; ++index) {
        stereo.left[index] += stereo.left[loop + index];
        stereo.right[index] += stereo.right[loop + index];
    }
    stereo.left.resize(loop);
    stereo.right.resize(loop);
    master(stereo);
    return stereo;
}

QString defaultFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/FilmScores"_s;
}

QString existingFile(domain::FilmMood mood, const QString &folder)
{
    const QString path = folder + u'/' + fileName(mood);
    return QFile::exists(path) ? path : QString();
}

QString file(domain::FilmMood mood, const QString &folder)
{
    if (const QString made = existingFile(mood, folder); !made.isEmpty())
        return made;
    if (!QDir().mkpath(folder))
        return {};
    const QString path = folder + u'/' + fileName(mood);
    return writeWav(render(FilmScore(mood)), sampleRate, path) ? path : QString();
}

bool writeWav(const Stereo &samples, double rate, const QString &path)
{
    // Written next to it first (QSaveFile): a half-written file is never taken for a finished one.
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    const auto frames = quint32(std::min(samples.left.size(), samples.right.size()));
    const quint32 dataBytes = frames * 4;
    QByteArray header;
    auto put32 = [&](quint32 value) {
        char bytes[4];
        qToLittleEndian(value, bytes);
        header.append(bytes, 4);
    };
    auto put16 = [&](quint16 value) {
        char bytes[2];
        qToLittleEndian(value, bytes);
        header.append(bytes, 2);
    };
    header.append("RIFF");
    put32(36 + dataBytes);
    header.append("WAVEfmt ");
    put32(16);
    put16(1); // PCM
    put16(2);
    put32(quint32(rate));
    put32(quint32(rate) * 4);
    put16(4);
    put16(16);
    header.append("data");
    put32(dataBytes);
    out.write(header);
    QByteArray data(qsizetype(dataBytes), Qt::Uninitialized);
    auto *target = reinterpret_cast<uchar *>(data.data());
    for (quint32 frame = 0; frame < frames; ++frame) {
        const auto l = qint16(std::lround(std::clamp(samples.left[frame], -1.0f, 1.0f) * 32767));
        const auto r = qint16(std::lround(std::clamp(samples.right[frame], -1.0f, 1.0f) * 32767));
        qToLittleEndian(l, target + frame * 4);
        qToLittleEndian(r, target + frame * 4 + 2);
    }
    out.write(data);
    return out.commit();
}

Stereo readWav(const QString &path, double *rate)
{
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = in.readAll();
    if (bytes.size() < 44 || !bytes.startsWith("RIFF"))
        return {};
    const auto *raw = reinterpret_cast<const uchar *>(bytes.constData());
    if (rate)
        *rate = qFromLittleEndian<quint32>(raw + 24);
    const auto channels = qFromLittleEndian<quint16>(raw + 22);
    const auto bits = qFromLittleEndian<quint16>(raw + 34);
    if (channels != 2 || bits != 16)
        return {};
    const qsizetype dataStart = 44;
    const qsizetype frames = (bytes.size() - dataStart) / 4;
    Stereo result{Buffer(size_t(frames)), Buffer(size_t(frames))};
    for (qsizetype frame = 0; frame < frames; ++frame) {
        result.left[size_t(frame)] = float(qFromLittleEndian<qint16>(raw + dataStart + frame * 4)) / 32767.0f;
        result.right[size_t(frame)] = float(qFromLittleEndian<qint16>(raw + dataStart + frame * 4 + 2)) / 32767.0f;
    }
    return result;
}

QByteArray soundtrack(const QString &scoreFile, double duration, int rate, double fadeOut)
{
    double sourceRate = 0;
    const Stereo score = readWav(scoreFile, &sourceRate);
    const auto frames = qsizetype(std::ceil(std::max(0.0, duration) * rate));
    QByteArray bytes(frames * 4, '\0');
    if (score.left.empty() || sourceRate <= 0)
        return bytes;
    auto *out = reinterpret_cast<qint16 *>(bytes.data());
    const auto length = double(score.left.size());
    for (qsizetype i = 0; i < frames; ++i) {
        const double t = double(i) / rate;
        const double position = std::fmod(t * sourceRate, length);
        const auto a = size_t(position);
        const size_t b = (a + 1) % score.left.size();
        const auto fraction = float(position - double(a));
        const auto gain = float(std::clamp(std::min(t / 1.0, (duration - t) / fadeOut), 0.0, 1.0));
        const float left = (score.left[a] * (1 - fraction) + score.left[b] * fraction) * gain;
        const float right = (score.right[a] * (1 - fraction) + score.right[b] * fraction) * gain;
        out[i * 2] = qint16(std::lround(std::clamp(left, -1.0f, 1.0f) * 32767));
        out[i * 2 + 1] = qint16(std::lround(std::clamp(right, -1.0f, 1.0f) * 32767));
    }
    return bytes;
}

} // namespace ncp::media::FilmScoreSynth
