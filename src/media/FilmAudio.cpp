// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FilmAudio.h"

#include <QAudioBuffer>
#include <QAudioDecoder>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QScopeGuard>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcFilmAudio, "ncp.media.filmaudio")

using namespace Qt::StringLiterals;

namespace ncp::media::FilmAudio {

double fadeOut(double duration)
{
    return std::max(0.0, std::min(2.5, duration / 3));
}

namespace {

/// Appends a decoded buffer to `out` as `channels` (1 or 2) floats at the buffer's own rate.
void append(const QAudioBuffer &buffer, int channels, std::vector<float> &out)
{
    const QAudioFormat format = buffer.format();
    const int inChannels = format.channelCount();
    const qsizetype frames = buffer.frameCount();
    if (inChannels <= 0 || frames <= 0)
        return;
    const auto *data = buffer.constData<uchar>();
    const int bytes = format.bytesPerSample();
    const auto sample = [&](qsizetype frame, int channel) -> float {
        const uchar *p = data + (frame * inChannels + channel) * bytes;
        return format.normalizedSampleValue(p);
    };
    out.reserve(out.size() + size_t(frames * channels));
    for (qsizetype f = 0; f < frames; ++f) {
        if (channels == 1) {
            float sum = 0;
            for (int c = 0; c < inChannels; ++c)
                sum += sample(f, c);
            out.push_back(sum / float(inChannels));
        } else {
            out.push_back(sample(f, 0));
            out.push_back(sample(f, inChannels > 1 ? 1 : 0));
        }
    }
}

} // namespace

Pcm decode(const QString &path, int rate, int channels, double maxSeconds, QString *error)
{
    channels = std::clamp(channels, 1, 2);
    if (!QFileInfo::exists(path)) {
        if (error)
            *error = u"no file"_s;
        return {};
    }
    QEventLoop loop;
#ifdef Q_OS_APPLE
    // Qt's AVFoundation decoder still has a block queued on its reading queue after stop(); destroying the decoder at
    // once lets that block use the freed dispatch queues (a crash seen with files without sound). The stopped decoder
    // is handed to the main thread and deleted a few seconds later instead.
    auto *owned = new QAudioDecoder;
    QAudioDecoder &decoder = *owned;
    const auto release = qScopeGuard([owned] {
        owned->disconnect();
        owned->moveToThread(QCoreApplication::instance()->thread());
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [owned] { QTimer::singleShot(3000, QCoreApplication::instance(), [owned] { delete owned; }); },
            Qt::QueuedConnection);
    });
#else
    QAudioDecoder decoder;
#endif
    Pcm native;
    native.channels = channels;
    bool failed = false;
    QObject::connect(&decoder, &QAudioDecoder::bufferReady, &loop, [&] {
        while (decoder.bufferAvailable()) {
            const QAudioBuffer buffer = decoder.read();
            if (!buffer.isValid())
                continue;
            if (native.rate == 0)
                native.rate = buffer.format().sampleRate();
            append(buffer, channels, native.samples);
        }
        if (maxSeconds > 0 && native.rate > 0 && native.seconds() >= maxSeconds) {
            decoder.stop();
            loop.quit();
        }
    });
    QObject::connect(&decoder, &QAudioDecoder::finished, &loop, &QEventLoop::quit);
    QObject::connect(&decoder, qOverload<QAudioDecoder::Error>(&QAudioDecoder::error), &loop, [&](QAudioDecoder::Error) {
        failed = true;
        if (error)
            *error = decoder.errorString();
        loop.quit();
    });
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, [&] {
        if (error)
            *error = u"decoding took too long"_s;
        loop.quit();
    });
    timeout.start(120'000);
    decoder.setSource(QUrl::fromLocalFile(path));
    decoder.start();
    if (!failed)
        loop.exec();
    decoder.stop();
    if (native.rate <= 0 || native.samples.empty()) {
        if (error && error->isEmpty())
            *error = failed ? decoder.errorString() : u"no sound"_s;
        qCDebug(lcFilmAudio) << "no sound from" << QFileInfo(path).fileName() << (error ? *error : QString());
        return {};
    }
    if (maxSeconds > 0 && native.seconds() > maxSeconds)
        native.samples.resize(size_t(qsizetype(maxSeconds * native.rate) * channels));
    return convert(native, rate, channels);
}

Pcm convert(const Pcm &input, int rate, int channels)
{
    Pcm out;
    out.rate = rate;
    out.channels = std::clamp(channels, 1, 2);
    if (input.isEmpty() || input.rate <= 0 || input.channels <= 0 || rate <= 0)
        return out;
    const qsizetype inFrames = input.frames();
    const qsizetype outFrames = qsizetype(std::floor(double(inFrames) * rate / input.rate));
    out.samples.resize(size_t(outFrames * out.channels));
    const auto at = [&](qsizetype frame, int channel) {
        frame = std::clamp<qsizetype>(frame, 0, inFrames - 1);
        if (input.channels == 1)
            return input.samples[size_t(frame)];
        if (out.channels == 1)
            return (input.samples[size_t(frame * 2)] + input.samples[size_t(frame * 2 + 1)]) / 2;
        return input.samples[size_t(frame * 2 + channel)];
    };
    const double step = double(input.rate) / rate;
    for (qsizetype f = 0; f < outFrames; ++f) {
        const double position = double(f) * step;
        const auto first = qsizetype(position);
        const float t = float(position - double(first));
        for (int c = 0; c < out.channels; ++c)
            out.samples[size_t(f * out.channels + c)] = at(first, c) * (1 - t) + at(first + 1, c) * t;
    }
    return out;
}

std::vector<float> loop(const Pcm &music, double duration)
{
    const qsizetype frames = qsizetype(std::ceil(std::max(0.0, duration) * music.rate));
    std::vector<float> mix(size_t(frames * 2), 0.0f);
    const Pcm stereo = music.channels == 2 ? music : convert(music, music.rate, 2);
    if (stereo.isEmpty())
        return mix;
    const size_t length = stereo.samples.size();
    for (size_t i = 0; i < mix.size(); ++i)
        mix[i] = stereo.samples[i % length];
    return mix;
}

void place(std::vector<float> &mix, int rate, const Pcm &clip, double start, double length)
{
    if (clip.isEmpty() || rate <= 0)
        return;
    const Pcm stereo = clip.channels == 2 && clip.rate == rate ? clip : convert(clip, rate, 2);
    const qsizetype first = qsizetype(std::llround(std::max(0.0, start) * rate));
    const qsizetype count = std::min(stereo.frames(), qsizetype(std::max(0.0, length) * rate));
    const qsizetype mixFrames = qsizetype(mix.size() / 2);
    for (qsizetype f = 0; f < count && first + f < mixFrames; ++f) {
        mix[size_t((first + f) * 2)] += stereo.samples[size_t(f * 2)];
        mix[size_t((first + f) * 2 + 1)] += stereo.samples[size_t(f * 2 + 1)];
    }
}

QByteArray toInt16(const std::vector<float> &mix, int rate, double fadeInSeconds, double fadeOutSeconds)
{
    const qsizetype frames = qsizetype(mix.size() / 2);
    QByteArray bytes(frames * 4, Qt::Uninitialized);
    auto *out = reinterpret_cast<qint16 *>(bytes.data());
    const double duration = double(frames) / std::max(1, rate);
    for (qsizetype f = 0; f < frames; ++f) {
        const double t = double(f) / rate;
        double gain = 1;
        if (fadeInSeconds > 0)
            gain = std::min(gain, t / fadeInSeconds);
        if (fadeOutSeconds > 0)
            gain = std::min(gain, (duration - t) / fadeOutSeconds);
        gain = std::clamp(gain, 0.0, 1.0);
        for (int c = 0; c < 2; ++c)
            out[f * 2 + c] = qint16(std::lround(std::clamp(double(mix[size_t(f * 2 + c)]) * gain, -1.0, 1.0) * 32767));
    }
    return bytes;
}

} // namespace ncp::media::FilmAudio
