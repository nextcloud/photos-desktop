// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FilmExportJob.h"

#ifdef Q_OS_MACOS
#include "FilmAssetWriter.h"
#include "FilmClipReader.h"
#endif
#include "FilmAudio.h" // media-finish
#include "FilmScoreSynth.h"

#include <QAudioBuffer>
#include <QAudioBufferInput>
#include <QBuffer>
#include <QFile>
#include <QImageReader>
#include <QLoggingCategory>
#include <QMediaFormat>
#include <QMediaPlayer>
#include <QtConcurrent/QtConcurrentRun>
#include <QVideoFrameFormat>
#include <QVideoFrameInput>
#include <QVideoSink>

#include <algorithm>
#include <cmath>
#include <utility>

Q_LOGGING_CATEGORY(lcFilmExportJob, "ncp.ui.film.export")

using namespace Qt::StringLiterals;
using namespace ncp::domain;

namespace ncp::media {

namespace {

constexpr int frameRate = 30;
constexpr int audioRate = 48'000;
/// Frames rendered ahead of the encoder at most.
constexpr size_t queueLimit = 8;

/// A clip's frame as kept until the render (JPEG: a 10-second clip stays small).
QByteArray clipJpeg(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPEG", 88);
    return bytes;
}

/// linux-pass: a rendered picture as a YUV 4:2:0 frame (BT.709, video range). From RGB frames Qt's FFmpeg encoder
/// chose 4:4:4 (H.264 "High 4:4:4 Predictive"), which most players and phones cannot play.
QVideoFrame yuv420Frame(const QImage &picture)
{
    const QImage image = picture.convertToFormat(QImage::Format_RGB32);
    QVideoFrameFormat format(image.size(), QVideoFrameFormat::Format_YUV420P);
    format.setColorSpace(QVideoFrameFormat::ColorSpace_BT709);
    format.setColorTransfer(QVideoFrameFormat::ColorTransfer_BT709);
    format.setColorRange(QVideoFrameFormat::ColorRange_Video);
    QVideoFrame frame(format);
    if (!frame.map(QVideoFrame::WriteOnly))
        return QVideoFrame(image);
    const int width = image.width();
    const int height = image.height();
    uchar *yPlane = frame.bits(0);
    uchar *uPlane = frame.bits(1);
    uchar *vPlane = frame.bits(2);
    const int yStride = frame.bytesPerLine(0);
    const int uStride = frame.bytesPerLine(1);
    const int vStride = frame.bytesPerLine(2);
    auto luma = [](int r, int g, int b) {
        return uchar(16 + (0.2126 * r + 0.7152 * g + 0.0722 * b) * 219.0 / 255.0 + 0.5);
    };
    for (int y = 0; y < height; y += 2) {
        const auto *row0 = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        const auto *row1 = reinterpret_cast<const QRgb *>(image.constScanLine(std::min(y + 1, height - 1)));
        uchar *y0 = yPlane + qsizetype(y) * yStride;
        uchar *y1 = yPlane + qsizetype(std::min(y + 1, height - 1)) * yStride;
        uchar *u = uPlane + qsizetype(y / 2) * uStride;
        uchar *v = vPlane + qsizetype(y / 2) * vStride;
        for (int x = 0; x < width; x += 2) {
            const int x1 = std::min(x + 1, width - 1);
            const QRgb p[4] = {row0[x], row0[x1], row1[x], row1[x1]};
            int r = 0, g = 0, b = 0;
            for (const QRgb c : p) {
                r += qRed(c);
                g += qGreen(c);
                b += qBlue(c);
            }
            y0[x] = luma(qRed(p[0]), qGreen(p[0]), qBlue(p[0]));
            y0[x1] = luma(qRed(p[1]), qGreen(p[1]), qBlue(p[1]));
            y1[x] = luma(qRed(p[2]), qGreen(p[2]), qBlue(p[2]));
            y1[x1] = luma(qRed(p[3]), qGreen(p[3]), qBlue(p[3]));
            const double rm = r / 4.0, gm = g / 4.0, bm = b / 4.0;
            u[x / 2] =
                uchar(std::clamp(128 + (-0.1146 * rm - 0.3854 * gm + 0.5 * bm) * 224.0 / 255.0 + 0.5, 0.0, 255.0));
            v[x / 2] =
                uchar(std::clamp(128 + (0.5 * rm - 0.4542 * gm - 0.0458 * bm) * 224.0 / 255.0 + 0.5, 0.0, 255.0));
        }
    }
    frame.unmap();
    return frame;
}
} // namespace

QByteArray FilmExportJob::soundtrack(const QString &scoreFile, double duration, int rate)
{
    return FilmScoreSynth::soundtrack(scoreFile, duration, rate, FilmPlan::fade + 0.8);
}

std::function<QImage(double)> FilmExportJob::frameSource() const
{
    if (frames)
        return frames;
    auto renderer = std::make_shared<FilmFrameRenderer>(input);
    return [renderer](double time) { return renderer->render(time); };
}

FilmExportJob::~FilmExportJob()
{
    cancelled = true;
    *clipStop = true;
    space.wakeAll();
    if (worker) {
        worker->wait();
        delete worker;
    }
    if (clipPlayer)
        clipPlayer->stop();
}

void FilmExportJob::start()
{
    report(0, Phase::Pictures);
    if (pipeline) {
        connect(pipeline, &ImagePipeline::loaded, this, [this](const QString &key) { pictureDone(key); });
        connect(pipeline, &ImagePipeline::failed, this, [this](const QString &key) { pictureDone(key); });
        for (const auto &key : keys) {
            if (!pipeline->cached(key).isNull() || QFile::exists(CachePaths::preview(pipeline->cacheDirectory(), key)))
                continue;
            pendingPictures.insert(key.cacheKey());
            pipeline->request(key, 1);
        }
    }
    // Never wait for ever: a picture that does not come is drawn from a smaller preview.
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this, [this] {
        pendingPictures.clear();
        picturesReady();
    });
    timeout.start(90'000);
    if (pendingPictures.isEmpty())
        QTimer::singleShot(0, this, [this] { picturesReady(); });
}

void FilmExportJob::pictureDone(const QString &key)
{
    if (!pendingPictures.remove(key))
        return;
    const double done = double(keys.size() - size_t(pendingPictures.size())) / double(std::max<size_t>(1, keys.size()));
    report(0.25 * done, Phase::Pictures);
    if (pendingPictures.isEmpty())
        picturesReady();
}

void FilmExportJob::picturesReady()
{
    timeout.stop();
    if (pipeline)
        disconnect(pipeline, nullptr, this, nullptr);
    snapshotPictures();
    nextClipOrRender();
}

void FilmExportJob::snapshotPictures()
{
    if (keys.empty())
        return;
    struct Pictures
    {
        QString directory;
        std::shared_ptr<RenditionHook> hook;
        std::vector<QImage> cached;
        std::vector<QImage> fallback;
    };
    auto pictures = std::make_shared<Pictures>();
    pictures->cached.resize(keys.size());
    pictures->fallback.resize(keys.size());
    if (pipeline) {
        pictures->directory = pipeline->cacheDirectory();
        pictures->hook = pipeline->renditionHook();
        for (size_t i = 0; i < keys.size(); ++i) {
            pictures->cached[i] = pipeline->cached(keys[i]);
            if (pictures->cached[i].isNull())
                pictures->fallback[i] = pipeline->bestCached(keys[i].fileId, keys[i].etag, 4096);
        }
    }
    input.picture = [shotKeys = keys, pictures](int shot) -> QImage {
        if (shot < 0 || size_t(shot) >= shotKeys.size())
            return {};
        const auto &key = shotKeys[size_t(shot)];
        QImage image = pictures->cached[size_t(shot)];
        if (image.isNull() && !pictures->directory.isEmpty()) {
            QImageReader reader(CachePaths::preview(pictures->directory, key));
            reader.setAutoTransform(true);
            image = reader.read();
            if (!image.isNull() && !key.edit.isEmpty() && pictures->hook)
                image = pictures->hook->render(key, image);
        }
        if (image.isNull())
            image = pictures->fallback[size_t(shot)];
        return image;
    };
}

void FilmExportJob::nextClipOrRender()
{
    if (cancelled)
        return;
    if (nextClip >= clipShots.size() || !clipSource || !clipSource->available()) {
        prepareSound();
        return;
    }
    const int shot = clipShots[nextClip];
    report(0.25 + 0.15 * double(nextClip) / double(clipShots.size()), Phase::Videos);
    const qint64 fileId = clipFileIds.value(shot);
    const QString cached = clipSource->cached(fileId);
    if (!cached.isEmpty()) {
        decodeClip(shot, cached);
        return;
    }
    clipSource->request(fileId, this, [this, shot](const QString &file) {
        if (file.isEmpty()) {
            ++nextClip;
            nextClipOrRender();
            return;
        }
        decodeClip(shot, file);
    });
}

void FilmExportJob::decodeClip(int shot, const QString &file)
{
    const FilmShot &s = input.plan.shots()[size_t(shot)];
    if (s.kind == FilmShot::Kind::Video)
        clipFiles.insert(shot, file); // media-finish: its sound, for a film without music
    const double wanted = s.kind == FilmShot::Kind::LivePhoto ? s.clip : std::min(s.clip, FilmPlan::longestClip) + 0.1;
    auto *player = new QMediaPlayer(this);
    auto *sink = new QVideoSink(player);
    clipPlayer = player;
    player->setVideoSink(sink);
    const QSize limit = input.size;
#ifdef Q_OS_MACOS
    // testdata: Qt's Darwin backend gives a QVideoSink no frames without a window (the clips came out black); the
    // frames are read with AVFoundation on a worker thread instead.
    QtConcurrent::run([file, wanted, limit, stop = clipStop] {
        std::vector<std::pair<double, QByteArray>> read;
        const bool ok = FilmClipReader::read(file, wanted, limit, [&](double time, const QImage &image) {
            if (*stop || time > wanted)
                return false;
            if (read.empty() || time > read.back().first)
                read.emplace_back(time, clipJpeg(image));
            return true;
        });
        if (!ok)
            qCWarning(lcFilmExportJob) << "clip not read:" << file;
        return read;
    }).then(this, [this, shot](std::vector<std::pair<double, QByteArray>> read) {
        (*clips)[shot].frames = std::move(read);
        ++nextClip;
        nextClipOrRender();
    });
    return;
#endif
    ClipFrames *clipFrames = &(*clips)[shot];
    auto done = [this, player] {
        if (!player->property("done").toBool()) {
            player->setProperty("done", true);
            player->stop();
            player->deleteLater();
            ++nextClip;
            QTimer::singleShot(0, this, [this] { nextClipOrRender(); });
        }
    };
    connect(sink, &QVideoSink::videoFrameChanged, this,
            [clipFrames, limit, wanted, done, player](const QVideoFrame &frame) {
                if (!frame.isValid() || player->property("done").toBool())
                    return;
                const double time = double(frame.startTime()) / 1e6;
                if (time > wanted) {
                    done();
                    return;
                }
                QImage image = frame.toImage();
                if (image.width() > limit.width() || image.height() > limit.height())
                    image = image.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                if (clipFrames->frames.empty() || time > clipFrames->frames.back().first)
                    clipFrames->frames.emplace_back(std::max(0.0, time), clipJpeg(image));
            });
    connect(player, &QMediaPlayer::mediaStatusChanged, this, [done](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::EndOfMedia || status == QMediaPlayer::InvalidMedia)
            done();
    });
    connect(player, &QMediaPlayer::errorOccurred, this, [done] { done(); });
    QTimer::singleShot(int((wanted * 2 + 8) * 1000), player, done);
    player->setSource(QUrl::fromLocalFile(file));
    player->play();
}

void FilmExportJob::prepareSound()
{
    if (cancelled)
        return;
    report(0.4, Phase::Sound);
    const double duration = this->duration(); // frames-only exports (the time-lapse) have no plan
    std::vector<std::pair<FilmSegment, QString>> clipSounds;
    if (clipSound) {
        for (const auto &segment : input.plan.segments()) {
            if (segment.kind == FilmSegment::Kind::Shot && clipFiles.contains(segment.index))
                clipSounds.emplace_back(segment, clipFiles.value(segment.index));
        }
    }
    QtConcurrent::run([score = scoreFile, music = musicFile, clipSounds, duration]() -> QByteArray {
        if (!score.isEmpty())
            return soundtrack(score, duration, audioRate);
        if (!music.isEmpty()) {
            const auto pcm = FilmAudio::decode(music, audioRate, 2, duration);
            if (pcm.isEmpty())
                return {};
            return FilmAudio::toInt16(FilmAudio::loop(pcm, duration), audioRate, FilmAudio::fadeIn,
                                      FilmAudio::fadeOut(duration));
        }
        if (clipSounds.empty())
            return {};
        std::vector<float> mix(size_t(std::ceil(duration * audioRate)) * 2, 0.0f);
        bool any = false;
        for (const auto &[segment, file] : clipSounds) {
            const auto pcm = FilmAudio::decode(file, audioRate, 2, segment.duration);
            if (pcm.isEmpty())
                continue;
            FilmAudio::place(mix, audioRate, pcm, segment.start, segment.duration);
            any = true;
        }
        return any ? FilmAudio::toInt16(mix, audioRate, FilmAudio::fadeIn, FilmAudio::fadeOut(duration)) : QByteArray();
    }).then(this, [this](const QByteArray &made) {
        sound = made;
        soundPrepared = true;
        render();
    });
}

void FilmExportJob::render()
{
    if (cancelled)
        return;
    report(0.4, Phase::Rendering);
    totalFrames = std::max(1, int(std::ceil(duration() * frameRate)));
#ifdef Q_OS_MACOS
    // Qt's Darwin backend takes no frames from the app: AVFoundation writes the video (FilmAssetWriter).
    renderWithAssetWriter();
    return;
#endif

    QVideoFrameFormat format(input.size, QVideoFrameFormat::Format_YUV420P); // linux-pass: see yuv420Frame()
    format.setColorSpace(QVideoFrameFormat::ColorSpace_BT709);
    format.setColorTransfer(QVideoFrameFormat::ColorTransfer_BT709);
    format.setColorRange(QVideoFrameFormat::ColorRange_Video);
    format.setStreamFrameRate(frameRate);
    videoInput = new QVideoFrameInput(format, this);
    capture.setVideoFrameInput(videoInput);
    connect(videoInput, &QVideoFrameInput::readyToSendVideoFrame, this, [this] { pump(); });
    if (!soundPrepared && !scoreFile.isEmpty())
        sound = soundtrack(scoreFile, duration(), audioRate);
    if (!sound.isEmpty()) { // media-finish: also own music and the videos' sound
        audioFormat.setSampleRate(audioRate);
        audioFormat.setChannelCount(2);
        audioFormat.setSampleFormat(QAudioFormat::Int16);
        audioInput = new QAudioBufferInput(audioFormat, this);
        capture.setAudioBufferInput(audioInput);
        connect(audioInput, &QAudioBufferInput::readyToSendAudioBuffer, this, [this] { pump(); });
    }
    capture.setRecorder(&recorder);
    QMediaFormat mediaFormat(QMediaFormat::MPEG4);
    mediaFormat.setVideoCodec(hevc ? QMediaFormat::VideoCodec::H265 : QMediaFormat::VideoCodec::H264);
    if (audioInput)
        mediaFormat.setAudioCodec(QMediaFormat::AudioCodec::AAC);
    recorder.setMediaFormat(mediaFormat);
    recorder.setVideoResolution(input.size);
    recorder.setVideoFrameRate(frameRate);
    recorder.setQuality(QMediaRecorder::HighQuality);
    if (audioInput) {
        recorder.setAudioSampleRate(audioRate);
        recorder.setAudioChannelCount(2);
    }
    recorder.setAutoStop(true);
    recorder.setOutputLocation(QUrl::fromLocalFile(path));
    connect(&recorder, &QMediaRecorder::errorOccurred, this, [this](QMediaRecorder::Error, const QString &message) {
        if (!cancelled)
            reportFailed(message);
    });
    connect(&recorder, &QMediaRecorder::recorderStateChanged, this, [this](QMediaRecorder::RecorderState state) {
        if (state == QMediaRecorder::StoppedState && videoEnded && !cancelled)
            reportDone();
    });

    // Frames are rendered on a worker thread, a few ahead of the encoder.
    worker = QThread::create([this, render = frameSource()] {
        for (int index = 0; index < totalFrames && !cancelled; ++index) {
            const QImage image = render(double(index) / frameRate);
            QVideoFrame frame = yuv420Frame(image);
            frame.setStartTime(qint64(index) * 1'000'000 / frameRate);
            frame.setEndTime(qint64(index + 1) * 1'000'000 / frameRate);
            {
                QMutexLocker lock(&mutex);
                while (queue.size() >= queueLimit && !cancelled)
                    space.wait(&mutex);
                if (cancelled)
                    return;
                queue.push_back(frame);
            }
            QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
        }
        rendered = true;
        QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
    });
    worker->start();
    recorder.record();
}

#ifdef Q_OS_MACOS
void FilmExportJob::renderWithAssetWriter()
{
    if (!soundPrepared && !scoreFile.isEmpty())
        sound = soundtrack(scoreFile, duration(), audioRate);
    const bool useHevc = hevc;
    worker = QThread::create([this, render = frameSource(), useHevc] {
        FilmAssetWriter writer;
        QString error;
        if (!writer.open(path, input.size, frameRate, useHevc, sound.isEmpty() ? 0 : audioRate, &error)) {
            QMetaObject::invokeMethod(this, [this, error] { reportFailed(error); });
            return;
        }
        const qsizetype bytesPerSecond = audioRate * 4;
        const qsizetype chunk = bytesPerSecond / 10;
        qsizetype sent = 0;
        auto fail = [&](const QString &message) {
            qCWarning(lcFilmExportJob) << "writer:" << message;
            writer.cancel();
            QMetaObject::invokeMethod(this, [this, message] { reportFailed(message); });
        };
        // Sends sound up to `until` bytes as far as the encoder takes it now.
        auto feedSound = [&](qsizetype until) {
            while (sent < until && writer.readyForAudio()) {
                const qsizetype size = std::min(chunk, until - sent);
                if (!writer.appendAudio(sound.mid(sent, size), sent / 4)) {
                    qCWarning(lcFilmExportJob) << "sound not taken at" << sent;
                    return false;
                }
                sent += size;
            }
            // All of it: the pictures need not wait for more.
            if (sent >= sound.size())
                writer.finishAudio();
            return true;
        };
        for (int index = 0; index < totalFrames; ++index) {
            const QImage frame = render(double(index) / frameRate);
            // The writer interleaves pictures and sound and says itself which one it wants next: sound goes in
            // whenever it takes it, pictures when they are ready.
            int waited = 0;
            while (!writer.readyForVideo()) {
                if (cancelled || writer.failed() || waited > 20'000) {
                    if (cancelled) {
                        writer.cancel();
                        return;
                    }
                    qCWarning(lcFilmExportJob)
                        << "video not taken at frame" << index << "sound sent" << sent << "of" << sound.size();
                    fail(writer.errorString());
                    return;
                }
                if (!feedSound(sound.size()))
                    return fail(writer.errorString());
                QThread::usleep(500);
                ++waited;
            }
            if (cancelled) {
                writer.cancel();
                return;
            }
            if (!writer.appendFrame(frame, index)) {
                qCWarning(lcFilmExportJob) << "frame not taken" << index;
                return fail(writer.errorString());
            }
            if (!feedSound(sound.size()))
                return fail(writer.errorString());
            const double progress = 0.4 + 0.58 * double(index + 1) / totalFrames;
            if (index % 10 == 0)
                QMetaObject::invokeMethod(this, [this, progress] { report(progress, Phase::Rendering); });
        }
        writer.finishVideo();
        for (int waited = 0; sent < sound.size() && waited < 20'000 && !writer.failed() && !cancelled; ++waited) {
            if (!feedSound(sound.size()))
                break;
            if (sent < sound.size())
                QThread::usleep(500);
        }
        QMetaObject::invokeMethod(this, [this] { report(0.99, Phase::Finishing); });
        const bool ok = writer.finish(&error);
        if (cancelled)
            return;
        QMetaObject::invokeMethod(this, [this, ok, error] { ok ? reportDone() : reportFailed(error); });
    });
    worker->start();
}
#endif

void FilmExportJob::pump()
{
    if (cancelled || !videoInput)
        return;
    while (!videoEnded) {
        QVideoFrame frame;
        {
            QMutexLocker lock(&mutex);
            if (queue.empty())
                break;
            frame = queue.front();
        }
        if (!videoInput->sendVideoFrame(frame))
            break;
        {
            QMutexLocker lock(&mutex);
            queue.pop_front();
        }
        space.wakeAll();
        ++framesSent;
        report(0.4 + 0.58 * double(framesSent) / totalFrames, Phase::Rendering);
    }
    if (audioInput && !audioEnded) {
        const qsizetype bytesPerSecond = audioRate * 4;
        const auto videoBytes = qsizetype((double(framesSent) / frameRate + 1.0) * bytesPerSecond) & ~qsizetype(3);
        while (soundSent < sound.size() && soundSent < videoBytes) {
            const qsizetype chunk = std::min<qsizetype>(bytesPerSecond / 4, sound.size() - soundSent);
            const qint64 start = qint64(double(soundSent) / bytesPerSecond * 1e6);
            if (!audioInput->sendAudioBuffer(QAudioBuffer(sound.mid(soundSent, chunk), audioFormat, start)))
                break;
            soundSent += chunk;
        }
        if (soundSent >= sound.size() && audioInput->sendAudioBuffer(QAudioBuffer()))
            audioEnded = true;
    }
    bool empty = false;
    {
        QMutexLocker lock(&mutex);
        empty = queue.empty();
    }
    if (rendered && empty && !videoEnded && framesSent >= totalFrames) {
        if (videoInput->sendVideoFrame(QVideoFrame())) {
            videoEnded = true;
            report(0.99, Phase::Finishing);
        }
    }
}

} // namespace ncp::media
