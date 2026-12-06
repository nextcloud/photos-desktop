// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Films (SPEC-2026-11-27 §7.1, Apple §15.1 MF-2): the Mac's own video writer (AVFoundation's AVAssetWriter) for the
// video export. Qt's media recorder takes frames from the app (`QVideoFrameInput`) only with its FFmpeg backend; Qt
// builds that use the native Darwin backend (Homebrew's) cannot, so on the Mac the export writes H.264/HEVC and AAC
// with AVFoundation directly. Blocking calls for the export's worker thread. macOS only.

#pragma once

#include <QByteArray>
#include <QImage>
#include <QSize>
#include <QString>

namespace ncp::media {

class FilmAssetWriter
{
public:
    FilmAssetWriter();
    ~FilmAssetWriter();
    FilmAssetWriter(const FilmAssetWriter &) = delete;
    FilmAssetWriter &operator=(const FilmAssetWriter &) = delete;

    /// Starts an MP4 at `path`. `audioRate` 0: no sound track.
    bool open(const QString &path, QSize size, int frameRate, bool hevc, int audioRate, QString *error);
    /// Whether the encoder takes more pictures / sound now (it interleaves them, so one waits for the other).
    bool readyForVideo() const;
    bool readyForAudio() const;
    /// The writer failed (its error is in `errorString`).
    bool failed() const;
    QString errorString() const;
    /// Appends frame `index` (call when `readyForVideo`). The image is converted to 32-bit BGRA if needed.
    bool appendFrame(const QImage &image, qint64 index);
    /// Appends 16-bit interleaved stereo samples starting at sample `start` (call when `readyForAudio`).
    bool appendAudio(const QByteArray &samples, qint64 start);
    /// No more pictures: the rest of the sound can go in without waiting for them.
    void finishVideo();
    /// No more sound: the rest of the pictures can go in without waiting for it.
    void finishAudio();
    /// Finishes the file (waits for it).
    bool finish(QString *error);
    /// Stops and removes the unfinished file.
    void cancel();

private:
    struct Private;
    Private *d;
};

} // namespace ncp::media
