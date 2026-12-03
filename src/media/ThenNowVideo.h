// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: the frames of a "Then and now" time-lapse video (Apple §15.6 TN-4, Apple TimeLapseVideo): each year's
// photo aspect-filled, cross-faded and slowly zoomed as `domain::TimeLapsePlan` says (1.6 s hold, 0.9 s fade, no
// loop), the year large and white in the lower left corner. 1920 × 1080, or 1080 × 1920 when most photos are
// portrait. The film export (`ui::FilmExporter`) encodes them (AVAssetWriter on the Mac, Qt's FFmpeg recorder with
// YUV 4:2:0 elsewhere). Rendering is const after construction, so frames can be drawn on the encoder's thread.
// Ported from photos-apple: PhotosMedia/ThenAndNowMedia.swift (TimeLapseVideo).

#pragma once

#include "domain/ThenNow.h"

#include <QImage>
#include <QRectF>
#include <QSize>
#include <QString>

#include <vector>

namespace ncp::media {

class ThenNowVideo
{
public:
    struct Frame
    {
        QImage image;
        /// The year.
        QString caption;
    };

    /// The video's size: portrait (`shortSide` × 16/9 · `shortSide`) when most pictures are portrait, else landscape.
    static QSize size(const std::vector<QImage> &images, int shortSide = 1080);
    /// The rectangle that aspect-fills `bounds` with a picture of `image`, grown by `scale` around the middle.
    static QRectF filled(const QSizeF &image, const QRectF &bounds, double scale);
    /// The plan of the exported video (Apple: the same as the player's timing without the loop).
    static domain::TimeLapsePlan plan(int count);

    ThenNowVideo(std::vector<Frame> frames, QSize size, domain::TimeLapsePlan plan);

    QSize size() const { return m_size; }
    double duration() const { return m_plan.duration(); }
    /// The frame at `time` seconds: black, the photo, the next one faded in over it, the caption of the more visible.
    QImage render(double time) const;

private:
    struct Prepared
    {
        QImage image;
        QImage caption;
        QPointF captionAt;
    };
    std::vector<Prepared> m_frames;
    QSize m_size;
    domain::TimeLapsePlan m_plan;
};

} // namespace ncp::media
