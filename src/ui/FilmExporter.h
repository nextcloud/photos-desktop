// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Export as video (SPEC-2026-11-27 §7.1 → Apple §15.1 MF-2): renders the film's plan offscreen
// (`media::FilmFrameRenderer` on a worker thread, the same plan, camera, title, flights and look as the player) and
// encodes it to MP4 with `QMediaRecorder` fed by `QVideoFrameInput` and `QAudioBufferInput` (Qt 6.8+): H.264 (or HEVC)
// video and the style's score as AAC sound, looped and faded in and out. 1080p or 720p at 30 frames a second; progress
// and Cancel. The pictures are the 4096-pixel previews; videos and Live Photo motion come from the originals, decoded
// before rendering. Also writes the year in review's cards as a video (cards cross-faded, about one picture each).
// Ported in spirit from photos-apple: PhotosMedia/FilmExporter.swift, PhotosAppUI/Discover/MemoryFilmExport.swift.

#pragma once

#include "domain/FilmPlan.h"

#include <QImage>
#include <QObject>
#include <QUrl>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

#include <functional>
#include <memory>

namespace ncp::media {
struct FilmExportJob;
}

namespace ncp::ui {

class FilmController;

class FilmExporter : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::ui::FilmController *controller READ controller WRITE setController NOTIFY controllerChanged)
    /// 1080 or 720 (the frame's shorter side).
    Q_PROPERTY(int resolution READ resolution WRITE setResolution NOTIFY settingsChanged)
    /// "h264" (most compatible) or "hevc" (smaller); remembered.
    Q_PROPERTY(QString codec READ codec WRITE setCodec NOTIFY settingsChanged)
    Q_PROPERTY(QStringList codecs READ codecs CONSTANT)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(bool finished READ finished NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString phase READ phase NOTIFY progressChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString outputPath READ outputPath NOTIFY stateChanged)
    Q_PROPERTY(QString outputFolder READ outputFolder NOTIFY stateChanged)
    /// What the video's sound will be ("The Cinematic music", "No music").
    Q_PROPERTY(QString soundNote READ soundNote NOTIFY controllerChanged)

public:
    explicit FilmExporter(QObject *parent = nullptr);
    ~FilmExporter() override;

    FilmController *controller() const { return m_controller; }
    void setController(FilmController *controller);
    int resolution() const { return m_resolution; }
    void setResolution(int resolution);
    QString codec() const { return m_codec; }
    void setCodec(const QString &codec);
    QStringList codecs() const;
    bool running() const { return m_job != nullptr; }
    bool finished() const { return m_finished; }
    double progress() const { return m_progress; }
    QString phase() const { return m_phase; }
    QString error() const { return m_error; }
    QString outputPath() const { return m_outputPath; }
    QString outputFolder() const;
    QString soundNote() const;

    /// Exports the controller's film to `path` (empty: a new file in the Movies/Videos folder named after the film).
    Q_INVOKABLE void start(const QString &path = {});
    /// Collects a prepared card (a QImage, e.g. from `grabToImage`) for `startCards`.
    Q_INVOKABLE void addCard(const QVariant &image);
    /// Exports the collected cards as a film, cross-faded, and forgets them.
    Q_INVOKABLE void startCards(const QString &title, const QString &path = {});
    /// create-finish: exports pictures drawn by `frame(seconds)` for `duration` seconds at `size`, without sound (the
    /// then-and-now time-lapse); `frame` is called on the encoder's worker thread.
    void startFrames(const QString &title, double duration, QSize size, std::function<QImage(double)> frame,
                     const QString &path = {});
    Q_INVOKABLE void cancel();
    /// A copy of the video of its own for the upload queue (the original may be moved or deleted meanwhile); empty on
    /// failure. Copies older than a day are removed.
    Q_INVOKABLE QString uploadCopy() const;
    Q_INVOKABLE void showInFolder() const;
    /// Saves an image (a card grabbed by QML) as PNG into a folder given as a URL; false when it cannot be written.
    Q_INVOKABLE bool saveImage(const QVariant &image, const QUrl &folder, const QString &name) const;

    /// The codecs the platform's media backend can encode into MP4 here ("h264", "hevc").
    static QStringList availableCodecs();
    /// A file path in `folder` named after `title` that does not exist yet ("Title.mp4", "Title (2).mp4").
    static QString uniquePath(const QString &folder, const QString &title);
    /// The film's sound for the video: the score looped over `duration`, faded in and out, as 16-bit stereo at `rate`.
    static QByteArray soundtrack(const QString &scoreFile, double duration, int rate);

Q_SIGNALS:
    void controllerChanged();
    void settingsChanged();
    void stateChanged();
    void progressChanged();

private:
    /// A job that reports to this exporter.
    std::unique_ptr<media::FilmExportJob> newJob();
    void begin(std::unique_ptr<media::FilmExportJob> job, const QString &path, const QString &title);
    void setProgress(double progress, const QString &phase);
    void finish(const QString &error);

    QPointer<FilmController> m_controller;
    int m_resolution = 1080;
    QString m_codec = QStringLiteral("h264");
    std::unique_ptr<media::FilmExportJob> m_job;
    bool m_finished = false;
    double m_progress = 0;
    QString m_phase;
    QString m_error;
    QString m_outputPath;
    std::vector<QImage> m_cards;
};

} // namespace ncp::ui
