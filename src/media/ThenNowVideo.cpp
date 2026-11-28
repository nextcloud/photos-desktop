// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosMedia/ThenAndNowMedia.swift (TimeLapseVideo).

#include "ThenNowVideo.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace ncp::media {

namespace {

/// The year, large and white with a soft shadow, as an image of its own (drawn once, placed on every frame).
QImage captionImage(const QString &text, const QSize &video)
{
    if (text.isEmpty())
        return {};
    const double fontSize = std::min(video.width(), video.height()) * 0.09;
    QFont font;
    font.setPixelSize(std::max(8, int(std::lround(fontSize))));
    font.setWeight(QFont::Bold);
    const QFontMetricsF metrics(font);
    const int pad = int(std::ceil(fontSize * 0.5));
    const QSize size(int(std::ceil(metrics.horizontalAdvance(text))) + 2 * pad, int(std::ceil(metrics.height())) + 2 * pad);
    // The shadow: the text in black, made soft by drawing it small and enlarging it again.
    QImage shadow(size, QImage::Format_ARGB32_Premultiplied);
    shadow.fill(Qt::transparent);
    {
        QPainter painter(&shadow);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setFont(font);
        painter.setPen(QColor(0, 0, 0, 200));
        painter.drawText(QPointF(pad, pad + metrics.ascent()), text);
    }
    const int factor = 6;
    shadow = shadow.scaled(std::max(1, size.width() / factor), std::max(1, size.height() / factor), Qt::IgnoreAspectRatio,
                           Qt::SmoothTransformation)
                 .scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage result(size, QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.drawImage(0, 0, shadow);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(QPointF(pad, pad + metrics.ascent()), text);
    return result;
}

} // namespace

QSize ThenNowVideo::size(const std::vector<QImage> &images, int shortSide)
{
    const int longSide = shortSide * 16 / 9;
    const auto portrait = std::count_if(images.begin(), images.end(), [](const QImage &image) { return image.height() > image.width(); });
    return portrait * 2 > qsizetype(images.size()) ? QSize(shortSide, longSide) : QSize(longSide, shortSide);
}

QRectF ThenNowVideo::filled(const QSizeF &image, const QRectF &bounds, double scale)
{
    if (image.isEmpty())
        return bounds;
    const double fill = std::max(bounds.width() / image.width(), bounds.height() / image.height()) * scale;
    const double width = image.width() * fill;
    const double height = image.height() * fill;
    return {bounds.center().x() - width / 2, bounds.center().y() - height / 2, width, height};
}

domain::TimeLapsePlan ThenNowVideo::plan(int count)
{
    return domain::TimeLapsePlan::make(count);
}

ThenNowVideo::ThenNowVideo(std::vector<Frame> frames, QSize size, domain::TimeLapsePlan plan)
    : m_size(size)
    , m_plan(plan)
{
    const QRectF bounds(QPointF(0, 0), QSizeF(size));
    const double margin = std::min(size.width(), size.height()) * 0.06;
    for (auto &frame : frames) {
        Prepared prepared;
        // Scaled to the video once (each frame then only moves and slightly grows it), not once per frame.
        if (!frame.image.isNull()) {
            const QRectF rect = filled(frame.image.size(), bounds, 1);
            prepared.image = frame.image.scaled(std::max(1, int(std::lround(rect.width()))), std::max(1, int(std::lround(rect.height()))),
                                                Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                 .convertToFormat(QImage::Format_RGB32);
        }
        prepared.caption = captionImage(frame.caption, size);
        if (!prepared.caption.isNull()) {
            // The text's baseline area sits `margin` above the bottom and from the left edge (the image has padding).
            const double pad = std::ceil(std::min(size.width(), size.height()) * 0.09 * 0.5);
            prepared.captionAt = QPointF(margin - pad, size.height() - margin - prepared.caption.height() + pad);
        }
        m_frames.push_back(std::move(prepared));
    }
}

QImage ThenNowVideo::render(double time) const
{
    QImage frame(m_size, QImage::Format_RGB32);
    frame.fill(Qt::black);
    if (m_frames.empty())
        return frame;
    const auto moment = m_plan.moment(time);
    const QRectF bounds(QPointF(0, 0), QSizeF(m_size));
    QPainter painter(&frame);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    auto draw = [&](int index, double scale, double opacity) {
        if (index < 0 || size_t(index) >= m_frames.size() || m_frames[size_t(index)].image.isNull())
            return;
        const QImage &image = m_frames[size_t(index)].image;
        painter.setOpacity(opacity);
        painter.drawImage(filled(image.size(), bounds, scale), image);
    };
    draw(moment.from, moment.fromScale, 1);
    if (moment.mix > 0)
        draw(moment.to, moment.toScale, moment.mix);
    painter.setOpacity(1);
    const int captioned = moment.captioned();
    if (captioned >= 0 && size_t(captioned) < m_frames.size() && !m_frames[size_t(captioned)].caption.isNull())
        painter.drawImage(m_frames[size_t(captioned)].captionAt, m_frames[size_t(captioned)].caption);
    painter.end();
    return frame;
}

} // namespace ncp::media
