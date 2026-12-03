// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FilmExporter.h"

#include "FilmController.h"
#ifdef Q_OS_MACOS
#include "FilmAssetWriter.h"
#include "FilmClipReader.h"
#endif
#include "VideoController.h"
#include "core/Session.h"
#include "domain/FilmScore.h"
#include "media/FilmAudio.h" // media-finish
#include "media/FilmFrameRenderer.h"
#include "media/FilmScoreSynth.h"
#include "media/ImagePipeline.h"

#include <QAudioBuffer>
#include <QAudioBufferInput>
#include <QAudioFormat>
#include <QBuffer>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLoggingCategory>
#include <QMediaCaptureSession>
#include <QMediaFormat>
#include <QMediaPlayer>
#include <QMediaRecorder>
#include <QMutex>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QVideoFrame>
#include <QVideoFrameFormat>
#include <QVideoFrameInput>
#include <QVideoSink>
#include <QWaitCondition>

#include <algorithm>
#include <atomic>
#include <utility>
#include <cmath>
#include <deque>

Q_LOGGING_CATEGORY(lcFilmExport, "ncp.ui.film.export")

using namespace Qt::StringLiterals;
using namespace ncp::domain;

namespace ncp::ui {

namespace {
constexpr int frameRate = 30;
constexpr int audioRate = 48'000;
/// Frames rendered ahead of the encoder at most.
constexpr size_t queueLimit = 8;

/// Decoded frames of a clip, kept small (JPEG in memory) until they are drawn.
/// A clip's frame as kept until the render (JPEG: a 10-second clip stays small).
QByteArray clipJpeg(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPEG", 88);
    return bytes;
}

struct ClipFrames
{
    std::vector<std::pair<double, QByteArray>> frames;

    QImage at(double elapsed) const
    {
        if (frames.empty())
            return {};
        // The last frame at or before `elapsed` (a short clip holds its last frame).
        auto it = std::upper_bound(frames.begin(), frames.end(), elapsed,
                                   [](double t, const std::pair<double, QByteArray> &f) { return t < f.first; });
        if (it != frames.begin())
            --it;
        return QImage::fromData(it->second, "JPEG");
    }
};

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
    auto luma = [](int r, int g, int b) { return uchar(16 + (0.2126 * r + 0.7152 * g + 0.0722 * b) * 219.0 / 255.0 + 0.5); };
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
            u[x / 2] = uchar(std::clamp(128 + (-0.1146 * rm - 0.3854 * gm + 0.5 * bm) * 224.0 / 255.0 + 0.5, 0.0, 255.0));
            v[x / 2] = uchar(std::clamp(128 + (0.5 * rm - 0.4542 * gm - 0.0458 * bm) * 224.0 / 255.0 + 0.5, 0.0, 255.0));
        }
    }
    frame.unmap();
    return frame;
}
} // namespace

/// One export: prepares the pictures and clips, renders on a worker thread and feeds the recorder.
struct FilmExportJob : public QObject
{
    FilmExporter *owner = nullptr;
    QPointer<core::Session> session;
    /// The session's pipeline; used on this (the main) thread only.
    QPointer<media::ImagePipeline> pipeline;
    media::FilmFrameRenderer::Input input;
    std::vector<media::ImageKey> keys;
    QString scoreFile;
    // media-finish: the user's own music, or (without music) the videos' own sound at their places.
    QString musicFile;
    bool clipSound = false;
    QHash<int, QString> clipFiles;
    QString path;
    std::shared_ptr<QHash<int, ClipFrames>> clips = std::make_shared<QHash<int, ClipFrames>>();
    std::vector<QImage> cards;
    /// create-finish: frames drawn by the caller instead of a film plan (the then-and-now time-lapse), and their length.
    std::function<QImage(double)> frames;
    double framesDuration = 0;

    double duration() const { return frames ? framesDuration : input.plan.duration(); }
    /// What draws the frame at a time: the caller's function or the film renderer.
    std::function<QImage(double)> frameSource() const
    {
        if (frames)
            return frames;
        auto renderer = std::make_shared<media::FilmFrameRenderer>(input);
        return [renderer](double time) { return renderer->render(time); };
    }

    // Preparing
    QSet<QString> pendingPictures;
    std::vector<int> clipShots;
    size_t nextClip = 0;
    QPointer<QMediaPlayer> clipPlayer;
    std::shared_ptr<std::atomic<bool>> clipStop = std::make_shared<std::atomic<bool>>(false); // testdata
    QTimer timeout;

    // Rendering and encoding
    QMediaCaptureSession capture;
    QMediaRecorder recorder;
    QVideoFrameInput *videoInput = nullptr;
    QAudioBufferInput *audioInput = nullptr;
    QAudioFormat audioFormat;
    QByteArray sound;
    qsizetype soundSent = 0;
    QThread *worker = nullptr;
    QMutex mutex;
    QWaitCondition space;
    std::deque<QVideoFrame> queue;
    std::atomic<bool> cancelled = false;
    std::atomic<bool> rendered = false;
    int totalFrames = 0;
    int framesSent = 0;
    bool videoEnded = false;
    bool audioEnded = false;

    ~FilmExportJob() override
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

    void start()
    {
        owner->setProgress(0, FilmExporter::tr("Preparing pictures…"));
        auto *pipeline = session ? session->pipeline() : nullptr;
        if (pipeline) {
            connect(pipeline, &media::ImagePipeline::loaded, this, [this](const QString &key) { pictureDone(key); });
            connect(pipeline, &media::ImagePipeline::failed, this, [this](const QString &key) { pictureDone(key); });
            for (const auto &key : keys) {
                if (!pipeline->cached(key).isNull() || QFile::exists(media::CachePaths::preview(pipeline->cacheDirectory(), key)))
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

    void pictureDone(const QString &key)
    {
        if (!pendingPictures.remove(key))
            return;
        const double done = double(keys.size() - size_t(pendingPictures.size())) / double(std::max<size_t>(1, keys.size()));
        owner->setProgress(0.25 * done, FilmExporter::tr("Preparing pictures…"));
        if (pendingPictures.isEmpty())
            picturesReady();
    }

    void picturesReady()
    {
        timeout.stop();
        if (session)
            disconnect(session->pipeline(), nullptr, this, nullptr);
        snapshotPictures();
        nextClipOrRender();
    }

    /// What the render thread draws the shots from, taken here on the pipeline's own thread: the decodes in memory,
    /// the preview folder and the edit hook. The render thread never touches the pipeline (a QPointer is no guard
    /// across threads, and the account may close while the film renders); reading previews and rendering edits
    /// happen there without it.
    void snapshotPictures()
    {
        if (keys.empty())
            return;
        struct Pictures
        {
            QString directory;
            std::shared_ptr<media::RenditionHook> hook;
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
                QImageReader reader(media::CachePaths::preview(pictures->directory, key));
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

    // MARK: Clips

    void nextClipOrRender()
    {
        if (cancelled)
            return;
        if (nextClip >= clipShots.size() || !session) {
            prepareSound();
            return;
        }
        const int shot = clipShots[nextClip];
        owner->setProgress(0.25 + 0.15 * double(nextClip) / double(clipShots.size()), FilmExporter::tr("Preparing videos…"));
        const auto &source = owner->m_controller->sources()[size_t(shot)];
        const qint64 fileId = input.plan.shots()[size_t(shot)].kind == FilmShot::Kind::LivePhoto ? source.livePeer : source.fileId;
        const QString cached = session->cachedOriginal(fileId);
        if (!cached.isEmpty()) {
            decodeClip(shot, cached);
            return;
        }
        auto ready = std::make_shared<QMetaObject::Connection>();
        auto failed = std::make_shared<QMetaObject::Connection>();
        *ready = connect(session, &core::Session::originalReady, this, [this, shot, fileId, ready, failed](qint64 id, const QString &file) {
            if (id != fileId)
                return;
            disconnect(*ready);
            disconnect(*failed);
            decodeClip(shot, file);
        });
        *failed = connect(session, &core::Session::originalFailed, this, [this, fileId, ready, failed](qint64 id) {
            if (id != fileId)
                return;
            disconnect(*ready);
            disconnect(*failed);
            ++nextClip;
            nextClipOrRender();
        });
        session->requestOriginal(fileId);
    }

    /// Plays the clip silently into a video sink and keeps its frames (scaled to the film's frame, as JPEG).
    void decodeClip(int shot, const QString &file)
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
                qCWarning(lcFilmExport) << "clip not read:" << file;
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
        connect(sink, &QVideoSink::videoFrameChanged, this, [clipFrames, limit, wanted, done, player](const QVideoFrame &frame) {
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

    // MARK: Sound (media-finish)

    /// The film's sound, made on a worker thread before the frames: the style's score, the user's own music looped, or
    /// without music the videos' own sound at their places (as the Apple app: no mixing of the two), faded in and out.
    void prepareSound()
    {
        if (cancelled)
            return;
        owner->setProgress(0.4, FilmExporter::tr("Preparing sound…"));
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
                return FilmExporter::soundtrack(score, duration, audioRate);
            if (!music.isEmpty()) {
                const auto pcm = media::FilmAudio::decode(music, audioRate, 2, duration);
                if (pcm.isEmpty())
                    return {};
                return media::FilmAudio::toInt16(media::FilmAudio::loop(pcm, duration), audioRate, media::FilmAudio::fadeIn,
                                                 media::FilmAudio::fadeOut(duration));
            }
            if (clipSounds.empty())
                return {};
            std::vector<float> mix(size_t(std::ceil(duration * audioRate)) * 2, 0.0f);
            bool any = false;
            for (const auto &[segment, file] : clipSounds) {
                const auto pcm = media::FilmAudio::decode(file, audioRate, 2, segment.duration);
                if (pcm.isEmpty())
                    continue;
                media::FilmAudio::place(mix, audioRate, pcm, segment.start, segment.duration);
                any = true;
            }
            return any ? media::FilmAudio::toInt16(mix, audioRate, media::FilmAudio::fadeIn, media::FilmAudio::fadeOut(duration))
                       : QByteArray();
        }).then(this, [this](const QByteArray &made) {
            sound = made;
            soundPrepared = true;
            render();
        });
    }

    bool soundPrepared = false;

    // MARK: Rendering

    void render()
    {
        if (cancelled)
            return;
        owner->setProgress(0.4, FilmExporter::tr("Rendering…"));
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
            sound = FilmExporter::soundtrack(scoreFile, duration(), audioRate);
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
        mediaFormat.setVideoCodec(owner->m_codec == u"hevc" ? QMediaFormat::VideoCodec::H265 : QMediaFormat::VideoCodec::H264);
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
                owner->finish(message.isEmpty() ? FilmExporter::tr("The video could not be written.") : message);
        });
        connect(&recorder, &QMediaRecorder::recorderStateChanged, this, [this](QMediaRecorder::RecorderState state) {
            if (state == QMediaRecorder::StoppedState && videoEnded && !cancelled)
                owner->finish({});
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
    void renderWithAssetWriter()
    {
        if (!soundPrepared && !scoreFile.isEmpty())
            sound = FilmExporter::soundtrack(scoreFile, duration(), audioRate);
        const bool hevc = owner->m_codec == u"hevc";
        worker = QThread::create([this, render = frameSource(), hevc] {
            FilmAssetWriter writer;
            QString error;
            if (!writer.open(path, input.size, frameRate, hevc, sound.isEmpty() ? 0 : audioRate, &error)) {
                QMetaObject::invokeMethod(owner, [owner = owner, error] { owner->finish(error.isEmpty() ? FilmExporter::tr("The video could not be written.") : error); });
                return;
            }
            const qsizetype bytesPerSecond = audioRate * 4;
            const qsizetype chunk = bytesPerSecond / 10;
            qsizetype sent = 0;
            auto fail = [&](const QString &message) {
                qCWarning(lcFilmExport) << "writer:" << message;
                writer.cancel();
                QMetaObject::invokeMethod(owner, [owner = owner, message] {
                    owner->finish(message.isEmpty() ? FilmExporter::tr("The video could not be written.") : message);
                });
            };
            // Sends sound up to `until` bytes as far as the encoder takes it now.
            auto feedSound = [&](qsizetype until) {
                while (sent < until && writer.readyForAudio()) {
                    const qsizetype size = std::min(chunk, until - sent);
                    if (!writer.appendAudio(sound.mid(sent, size), sent / 4)) {
                        qCWarning(lcFilmExport) << "sound not taken at" << sent;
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
                        qCWarning(lcFilmExport) << "video not taken at frame" << index << "sound sent" << sent << "of" << sound.size();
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
                    qCWarning(lcFilmExport) << "frame not taken" << index;
                    return fail(writer.errorString());
                }
                if (!feedSound(sound.size()))
                    return fail(writer.errorString());
                const double progress = 0.4 + 0.58 * double(index + 1) / totalFrames;
                if (index % 10 == 0)
                    QMetaObject::invokeMethod(owner, [owner = owner, progress] { owner->setProgress(progress, FilmExporter::tr("Rendering…")); });
            }
            writer.finishVideo();
            for (int waited = 0; sent < sound.size() && waited < 20'000 && !writer.failed() && !cancelled; ++waited) {
                if (!feedSound(sound.size()))
                    break;
                if (sent < sound.size())
                    QThread::usleep(500);
            }
            QMetaObject::invokeMethod(owner, [owner = owner] { owner->setProgress(0.99, FilmExporter::tr("Finishing…")); });
            const bool ok = writer.finish(&error);
            if (cancelled)
                return;
            QMetaObject::invokeMethod(owner, [owner = owner, ok, error] {
                owner->finish(ok ? QString() : (error.isEmpty() ? FilmExporter::tr("The video could not be written.") : error));
            });
        });
        worker->start();
    }
#endif

    /// Sends what the encoder can take: video frames as they are rendered, the sound a little ahead of the pictures.
    void pump()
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
            owner->setProgress(0.4 + 0.58 * double(framesSent) / totalFrames, FilmExporter::tr("Rendering…"));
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
                owner->setProgress(0.99, FilmExporter::tr("Finishing…"));
            }
        }
    }
};

// MARK: - FilmExporter

FilmExporter::FilmExporter(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    m_codec = settings.value(u"films/exportCodec"_s, u"h264"_s).toString();
    m_resolution = settings.value(u"films/exportResolution"_s, 1080).toInt();
    if (!availableCodecs().contains(m_codec))
        m_codec = u"h264"_s;
}

FilmExporter::~FilmExporter() = default;

void FilmExporter::setController(FilmController *controller)
{
    if (m_controller == controller)
        return;
    m_controller = controller;
    Q_EMIT controllerChanged();
}

void FilmExporter::setResolution(int resolution)
{
    resolution = resolution <= 720 ? 720 : 1080;
    if (m_resolution == resolution)
        return;
    m_resolution = resolution;
    QSettings().setValue(u"films/exportResolution"_s, resolution);
    Q_EMIT settingsChanged();
}

void FilmExporter::setCodec(const QString &codec)
{
    if (m_codec == codec || !availableCodecs().contains(codec))
        return;
    m_codec = codec;
    QSettings().setValue(u"films/exportCodec"_s, codec);
    Q_EMIT settingsChanged();
}

QStringList FilmExporter::codecs() const
{
    return availableCodecs();
}

QStringList FilmExporter::availableCodecs()
{
    static const QStringList codecs = [] {
        QMediaFormat format(QMediaFormat::MPEG4);
        const auto supported = format.supportedVideoCodecs(QMediaFormat::Encode);
        QStringList result;
        if (supported.contains(QMediaFormat::VideoCodec::H264))
            result.append(u"h264"_s);
        if (supported.contains(QMediaFormat::VideoCodec::H265))
            result.append(u"hevc"_s);
        qCInfo(lcFilmExport) << "MP4 video codecs for export:" << result << "audio AAC:"
                             << format.supportedAudioCodecs(QMediaFormat::Encode).contains(QMediaFormat::AudioCodec::AAC);
        return result;
    }();
    return codecs;
}

QString FilmExporter::outputFolder() const
{
    return m_outputPath.isEmpty() ? QString() : QFileInfo(m_outputPath).absolutePath();
}

QString FilmExporter::soundNote() const
{
    // media-finish: own music, and the videos' own sound without music.
    if (m_controller && m_controller->soundtrack() == u"own")
        return tr("With your music “%1”.").arg(m_controller->ownMusicTitle());
    if (m_controller && m_controller->soundtrack() == u"none") {
        const auto &shots = m_controller->plan().shots();
        const bool videos = std::any_of(shots.begin(), shots.end(), [](const FilmShot &shot) { return shot.isVideo(); });
        return videos ? tr("No music; the videos keep their own sound.") : tr("The video has no music.");
    }
    if (!m_controller || m_controller->soundtrack() != u"style")
        return tr("The video has no music.");
    for (const auto &style : m_controller->styles()) {
        const auto map = style.toMap();
        if (map.value(u"id"_s) == m_controller->style())
            return tr("With the music of the %1 style.").arg(map.value(u"label"_s).toString());
    }
    return {};
}

QString FilmExporter::uniquePath(const QString &folder, const QString &title)
{
    QString base = title.trimmed();
    static const QRegularExpression forbidden(u"[\\\\/:*?\"<>|]"_s);
    base.replace(forbidden, u"-"_s);
    if (base.isEmpty())
        base = tr("Memory");
    QString candidate = folder + u'/' + base + u".mp4"_s;
    for (int n = 2; QFile::exists(candidate); ++n)
        candidate = folder + u'/' + base + u" (" + QString::number(n) + u").mp4";
    return candidate;
}

QByteArray FilmExporter::soundtrack(const QString &scoreFile, double duration, int rate)
{
    return media::FilmScoreSynth::soundtrack(scoreFile, duration, rate, FilmPlan::fade + 0.8);
}

void FilmExporter::start(const QString &requestedPath)
{
    if (m_job || !m_controller || !m_controller->loaded() || m_controller->plan().segments().empty())
        return;
    if (availableCodecs().isEmpty()) {
        m_error = tr("This computer cannot write MP4 videos (no H.264 encoder).");
        Q_EMIT stateChanged();
        return;
    }
    auto job = std::make_unique<FilmExportJob>();
    job->owner = this;
    job->session = m_controller->session();
    const FilmPlan &plan = m_controller->plan();
    const bool portrait = false;
    job->input.plan = plan;
    job->input.size = portrait ? QSize(m_resolution, m_resolution * 16 / 9) : QSize(m_resolution * 16 / 9, m_resolution);
    job->input.look = FilmStyles::look(m_controller->filmStyle());
    job->input.zoom = FilmStyles::zoom(m_controller->filmStyle());
    job->input.title = m_controller->title();
    job->input.subtitle = m_controller->subtitle();
    job->input.place = m_controller->place();
    job->input.focus = m_controller->focus();
    if (m_controller->soundtrack() == u"style")
        job->scoreFile = media::FilmScoreSynth::existingFile(FilmStyles::score(m_controller->filmStyle()));
    if (m_controller->soundtrack() == u"style" && job->scoreFile.isEmpty())
        job->scoreFile = media::FilmScoreSynth::file(FilmStyles::score(m_controller->filmStyle()));
    // media-finish: the user's own music; without music the videos keep their sound.
    if (m_controller->soundtrack() == u"own")
        job->musicFile = m_controller->ownMusicFile();
    job->clipSound = m_controller->soundtrack() == u"none";

    auto *pipeline = job->session ? job->session->pipeline() : nullptr;
    for (size_t i = 0; i < plan.shots().size(); ++i) {
        const auto &source = m_controller->sources()[i];
        media::ImageKey key;
        key.fileId = source.fileId;
        key.etag = source.etag;
        key.bucket = 4096;
        key.mimeType = source.mimeType;
        key.hasPreview = source.hasPreview;
        key.edit = pipeline ? pipeline->renditionTag(source.fileId) : QString();
        job->keys.push_back(key);
        const FilmShot &shot = plan.shots()[i];
        if (shot.kind == FilmShot::Kind::Video || shot.kind == FilmShot::Kind::LivePhoto)
            job->clipShots.push_back(int(i));
    }
    // The pictures are taken from the pipeline when they are ready (snapshotPictures), not from the render thread.
    job->pipeline = pipeline;
    job->input.clipFrame = [clips = job->clips](int shot, double elapsed) -> QImage {
        const auto it = clips->constFind(shot);
        return it == clips->constEnd() ? QImage() : it->at(elapsed);
    };
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    begin(std::move(job), requestedPath.isEmpty() ? uniquePath(folder, m_controller->title()) : requestedPath, m_controller->title());
}

void FilmExporter::addCard(const QVariant &image)
{
    const QImage card = image.value<QImage>();
    if (!card.isNull())
        m_cards.push_back(card.convertToFormat(QImage::Format_RGB32));
}

void FilmExporter::startCards(const QString &title, const QString &requestedPath)
{
    std::vector<QImage> cards = std::exchange(m_cards, {});
    if (m_job || cards.empty())
        return;
    auto job = std::make_unique<FilmExportJob>();
    job->owner = this;
    const FilmScore score(FilmMood::Cinematic);
    job->input.plan = FilmPlan::cards(int(cards.size()), score.rhythm());
    // Story-shaped (the cards' shape): 1080 × 1920.
    job->input.size = QSize(m_resolution, m_resolution * 16 / 9);
    job->input.card = [cards](int index) { return index >= 0 && size_t(index) < cards.size() ? cards[size_t(index)] : QImage(); };
    job->scoreFile = media::FilmScoreSynth::file(score.mood);
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    begin(std::move(job), requestedPath.isEmpty() ? uniquePath(folder, title) : requestedPath, title);
}

void FilmExporter::startFrames(const QString &title, double duration, QSize size, std::function<QImage(double)> frame,
                               const QString &requestedPath)
{
    if (m_job || !frame || duration <= 0 || size.isEmpty())
        return;
    if (availableCodecs().isEmpty()) {
        m_error = tr("This computer cannot write MP4 videos (no H.264 encoder).");
        Q_EMIT stateChanged();
        return;
    }
    auto job = std::make_unique<FilmExportJob>();
    job->owner = this;
    // Even sizes: YUV 4:2:0 halves both sides.
    job->input.size = QSize(size.width() & ~1, size.height() & ~1);
    job->frames = std::move(frame);
    job->framesDuration = duration;
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    begin(std::move(job), requestedPath.isEmpty() ? uniquePath(folder, title) : requestedPath, title);
}

void FilmExporter::begin(std::unique_ptr<FilmExportJob> job, const QString &path, const QString &)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile::remove(path);
    job->path = path;
    m_outputPath = path;
    m_error.clear();
    m_finished = false;
    m_job = std::move(job);
    Q_EMIT stateChanged();
    qCInfo(lcFilmExport) << "exporting" << m_job->duration() << "s at" << m_job->input.size << m_codec << "to" << path;
    m_job->start();
}

void FilmExporter::setProgress(double progress, const QString &phase)
{
    if (std::abs(progress - m_progress) < 0.002 && phase == m_phase)
        return;
    m_progress = progress;
    m_phase = phase;
    Q_EMIT progressChanged();
}

void FilmExporter::finish(const QString &error)
{
    if (!m_job)
        return;
    // Deleted later: this may be called from one of the job's own signal handlers.
    FilmExportJob *job = m_job.release();
    job->cancelled = true;
    job->space.wakeAll();
    QTimer::singleShot(0, this, [job] { delete job; });
    m_error = error;
    m_finished = error.isEmpty();
    if (!error.isEmpty()) {
        qCWarning(lcFilmExport) << "export failed:" << error;
        QFile::remove(m_outputPath);
    } else {
        qCInfo(lcFilmExport) << "exported" << m_outputPath << QFileInfo(m_outputPath).size() << "bytes";
    }
    setProgress(error.isEmpty() ? 1 : 0, error.isEmpty() ? tr("Done") : QString());
    Q_EMIT stateChanged();
}

void FilmExporter::cancel()
{
    if (!m_job)
        return;
    FilmExportJob *job = m_job.release();
    job->cancelled = true;
    job->space.wakeAll();
    job->recorder.stop();
    QTimer::singleShot(0, this, [job] { delete job; });
    QFile::remove(m_outputPath);
    m_outputPath.clear();
    m_finished = false;
    setProgress(0, {});
    Q_EMIT stateChanged();
}

QString FilmExporter::uploadCopy() const
{
    if (!m_finished || !QFile::exists(m_outputPath))
        return {};
    const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/film-uploads"_s;
    // Copies of earlier uploads, a day old: the upload queue is long done with them.
    QDirIterator old(root, QDir::Dirs | QDir::NoDotAndDotDot);
    while (old.hasNext()) {
        const QFileInfo info(old.next());
        if (info.lastModified().secsTo(QDateTime::currentDateTime()) > 86'400)
            QDir(info.absoluteFilePath()).removeRecursively();
    }
    const QString folder = root + u'/' + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!QDir().mkpath(folder))
        return {};
    const QString copy = folder + u'/' + QFileInfo(m_outputPath).fileName();
    return QFile::copy(m_outputPath, copy) ? copy : QString();
}

void FilmExporter::showInFolder() const
{
    if (!m_outputPath.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(outputFolder()));
}

} // namespace ncp::ui

namespace ncp::ui {

bool FilmExporter::saveImage(const QVariant &image, const QUrl &folder, const QString &name) const
{
    const QImage picture = image.value<QImage>();
    const QString directory = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    return !picture.isNull() && !directory.isEmpty() && picture.save(QDir(directory).filePath(name), "PNG");
}

} // namespace ncp::ui
