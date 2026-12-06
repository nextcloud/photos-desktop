// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The frames of a local video file as pictures, for the film export's video clips and the long exposure of a Live
// Photo. Qt's Darwin media backend gives a QVideoSink no frames unless a window draws them, so on the Mac the frames
// are read with AVFoundation's AVAssetReader (turned upright as the video says). Blocking; for worker threads. macOS
// only: the other platforms play the clip into a QVideoSink (FFmpeg backend).

#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#include <functional>

namespace ncp::media::FilmClipReader {

/// Reads the frames of `path` from its start up to `seconds` (0: all), each scaled to fit `limit` (an empty size: as
/// they are), and hands them to `frame` with their time in seconds; `frame` returns false to stop. False when the file
/// has no readable video (`error` says why).
bool read(const QString &path, double seconds, QSize limit, const std::function<bool(double, const QImage &)> &frame,
          QString *error = nullptr);

} // namespace ncp::media::FilmClipReader
