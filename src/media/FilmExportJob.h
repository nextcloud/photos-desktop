// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// One export of a film as a video (SPEC-2026-11-27 §7.1): prepares the pictures (from the image pipeline) and the
// clips (their frames, read ahead), makes the sound, renders the frames on a worker thread and writes H.264 or HEVC
// with AAC — with Qt Multimedia's recorder, on the Mac with AVFoundation (FilmAssetWriter; Qt's Darwin backend takes
// no frames from the app). Also writes cards (the year in review) and frames drawn by the caller (the then-and-now
// time-lapse). Lives on the thread that starts it; the caller (ui::FilmExporter) sets the fields, then start().
// It was inside ui/FilmExporter.cpp; the code is the same, its ties to the view model became the callbacks below.

#pragma once

#include "FilmFrameRenderer.h"
#include "ImagePipeline.h"

#include <QAudioFormat>
#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QMediaCaptureSession>
#include <QMediaRecorder>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QVideoFrame>
#include <QWaitCondition>

#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

class QAudioBufferInput;
class QMediaPlayer;
class QVideoFrameInput;

namespace ncp::media {

/// Where an export gets the original files of its video clips (the account's originals; `core::Session` in the app).
class FilmClipSource
{
public:
    virtual ~FilmClipSource() = default;
    /// Whether files can still be had (the account may close while the film is prepared).
    virtual bool available() const = 0;
    /// A local copy that is there already; empty when there is none.
    virtual QString cached(qint64 fileId) const = 0;
    /// Gets the file; `done` is called once in `context`'s thread with the local path, empty when it could not be had.
    virtual void request(qint64 fileId, QObject *context, std::function<void(const QString &file)> done) = 0;
};

/// One export: prepares the pictures and clips, renders on a worker thread and feeds the recorder.
struct FilmExportJob : public QObject
{
    /// Decoded frames of a clip, kept small (JPEG in memory: a 10-second clip stays small) until they are drawn.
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

    // MARK: What the caller sets before start()

    enum class Phase { Pictures, Videos, Sound, Rendering, Finishing };
    /// Progress (0…1) and what is being done; called on the job's thread.
    std::function<void(double progress, Phase phase)> onProgress;
    /// The export ended: written, or not (`error` is the writer's message and may be empty). Called on the job's
    /// thread; the job may be deleted from a later event, not from inside the call.
    std::function<void(bool ok, const QString &error)> onFinished;
    /// HEVC instead of H.264.
    bool hevc = false;
    /// Where the files of the video clips and Live Photo motions come from; none: the clips stay stills.
    std::unique_ptr<FilmClipSource> clipSource;
    /// Per clip shot (an index into the plan's shots) the file with its motion.
    QHash<int, qint64> clipFileIds;
    /// The session's pipeline; used on this (the main) thread only.
    QPointer<ImagePipeline> pipeline;
    FilmFrameRenderer::Input input;
    std::vector<ImageKey> keys;
    QString scoreFile;
    // media-finish: the user's own music, or (without music) the videos' own sound at their places.
    QString musicFile;
    bool clipSound = false;
    QHash<int, QString> clipFiles;
    QString path;
    std::shared_ptr<QHash<int, ClipFrames>> clips = std::make_shared<QHash<int, ClipFrames>>();
    std::vector<QImage> cards;
    /// create-finish: frames drawn by the caller instead of a film plan (the then-and-now time-lapse), and their
    /// length.
    std::function<QImage(double)> frames;
    double framesDuration = 0;

    double duration() const { return frames ? framesDuration : input.plan.duration(); }
    /// What draws the frame at a time: the caller's function or the film renderer.
    std::function<QImage(double)> frameSource() const;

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

    ~FilmExportJob() override;

    /// The score's sound for a film of `duration` seconds (16-bit stereo PCM at `rate`), faded out with the film.
    static QByteArray soundtrack(const QString &scoreFile, double duration, int rate);
    void start();
    void pictureDone(const QString &key);
    void picturesReady();

    /// What the render thread draws the shots from, taken here on the pipeline's own thread: the decodes in memory,
    /// the preview folder and the edit hook. The render thread never touches the pipeline (a QPointer is no guard
    /// across threads, and the account may close while the film renders); reading previews and rendering edits
    /// happen there without it.
    void snapshotPictures();

    // MARK: Clips
    void nextClipOrRender();

    /// Plays the clip silently into a video sink and keeps its frames (scaled to the film's frame, as JPEG).
    void decodeClip(int shot, const QString &file);

    // MARK: Sound (media-finish)

    /// The film's sound, made on a worker thread before the frames: the style's score, the user's own music looped, or
    /// without music the videos' own sound at their places (as the Apple app: no mixing of the two), faded in and out.
    void prepareSound();

    bool soundPrepared = false;

    // MARK: Rendering
    void render();

#ifdef Q_OS_MACOS
    void renderWithAssetWriter();
#endif

    /// Sends what the encoder can take: video frames as they are rendered, the sound a little ahead of the pictures.
    void pump();

private:
    void report(double progress, Phase phase)
    {
        if (onProgress)
            onProgress(progress, phase);
    }
    void reportDone()
    {
        if (onFinished)
            onFinished(true, {});
    }
    void reportFailed(const QString &error)
    {
        if (onFinished)
            onFinished(false, error);
    }
};

} // namespace ncp::media
