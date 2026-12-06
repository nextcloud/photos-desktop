// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotoGridBadges.h"

#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::ui::PhotoGridBadges {

QImage draw(const QString &name, double dpr, const QColor &accent)
{
    QImage image;
    auto canvas = [&](double w, double h) {
        image = QImage(QSize(int(std::ceil(w * dpr)), int(std::ceil(h * dpr))), QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);
        image.fill(Qt::transparent);
    };
    if (name == u"heart") {
        canvas(18, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath heart;
        heart.moveTo(9, 15.5);
        heart.cubicTo(9, 15.5, 2, 11, 2, 6.5);
        heart.cubicTo(2, 4, 4, 2.5, 6, 2.5);
        heart.cubicTo(7.5, 2.5, 8.5, 3.5, 9, 4.5);
        heart.cubicTo(9.5, 3.5, 10.5, 2.5, 12, 2.5);
        heart.cubicTo(14, 2.5, 16, 4, 16, 6.5);
        heart.cubicTo(16, 11, 9, 15.5, 9, 15.5);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 70));
        p.drawPath(heart.translated(0, 0.7));
        p.setBrush(Qt::white);
        p.drawPath(heart);
    } else if (name == u"check") {
        canvas(24, 24);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(Qt::white, 1.5));
        p.setBrush(accent);
        p.drawEllipse(QRectF(2, 2, 20, 20));
        QPainterPath tick;
        tick.moveTo(7, 12.5);
        tick.lineTo(10.5, 16);
        tick.lineTo(17, 9);
        p.setPen(QPen(Qt::white, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(tick);
    } else if (name == u"live") {
        // d8-quality: on a dark disc, so the white rings stay visible on bright photos (snow, sky, white walls).
        canvas(18, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 115));
        p.drawEllipse(QRectF(0.5, 0.5, 17, 17));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::white, 1.4, Qt::DotLine));
        p.drawEllipse(QRectF(2.5, 2.5, 13, 13));
        p.setPen(QPen(Qt::white, 1.4));
        p.drawEllipse(QRectF(5.5, 5.5, 7, 7));
        p.setBrush(Qt::white);
        p.drawEllipse(QRectF(7.5, 7.5, 3, 3));
    } else if (name == u"offline") {
        // share-offline: an arrow into a tray in a circle, white with a soft shadow like the other badges.
        canvas(18, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 90));
        p.drawEllipse(QRectF(1, 1.7, 16, 16));
        p.setPen(QPen(Qt::white, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QRectF(1.5, 1.5, 15, 15));
        p.drawLine(QPointF(9, 5), QPointF(9, 11.5));
        QPainterPath arrow;
        arrow.moveTo(6.2, 9.2);
        arrow.lineTo(9, 12);
        arrow.lineTo(11.8, 9.2);
        p.drawPath(arrow);
    } else if (name.startsWith(u"cull:")) {
        // photographer: the flag and the stars in a dark pill (Apple §15.2: top leading corner, stars hidden on small
        // tiles). "cull:<flag>:<rating>:<withStars>".
        const auto parts = name.split(u':');
        const int flag = parts.value(1).toInt();
        const int rating = parts.value(3) == u"1" ? parts.value(2).toInt() : 0;
        QFont font = QGuiApplication::font();
        font.setPointSizeF(font.pointSizeF() * 0.8);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics(font);
        const QString stars = rating > 0 ? QString(rating, QChar(0x2605)) : QString();
        const double flagWidth = flag ? 14 : 0;
        const double starsWidth = stars.isEmpty() ? 0 : metrics.horizontalAdvance(stars) + (flag ? 3 : 0);
        canvas(flagWidth + starsWidth + 10, 18);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 120));
        p.drawRoundedRect(QRectF(0, 0, image.width() / dpr, 18), 9, 9);
        double x = 5;
        if (flag == 1) {
            p.setBrush(QColor(0x34, 0xc7, 0x59));
            p.drawEllipse(QRectF(x, 2, 14, 14));
            QPainterPath tick;
            tick.moveTo(x + 3.8, 9.2);
            tick.lineTo(x + 6.2, 11.6);
            tick.lineTo(x + 10.4, 6.6);
            p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(tick);
        } else if (flag == 2) {
            p.setBrush(QColor(0xff, 0x45, 0x3a));
            p.drawEllipse(QRectF(x, 2, 14, 14));
            p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(x + 4.5, 6.5), QPointF(x + 9.5, 11.5));
            p.drawLine(QPointF(x + 9.5, 6.5), QPointF(x + 4.5, 11.5));
        }
        x += flagWidth + (flag ? 3 : 0);
        if (!stars.isEmpty()) {
            p.setFont(font);
            p.setPen(QColor(0xff, 0xcc, 0x00));
            p.drawText(QPointF(x, 9 + (metrics.ascent() - metrics.descent()) / 2), stars);
        }
    } else if (name.startsWith(u"backup-")) {
        // capture: a cloud in a dark disc — slashed (not backed up), with an arrow (uploading), with "!" (failed).
        canvas(20, 20);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(name == u"backup-failed" ? QColor(196, 43, 28, 230) : QColor(0, 0, 0, 120));
        p.drawEllipse(QRectF(1, 1, 18, 18));
        QPainterPath cloud;
        cloud.addEllipse(QRectF(4.6, 8.2, 5.2, 5.2));
        cloud.addEllipse(QRectF(7.2, 5.6, 6.4, 6.4));
        cloud.addEllipse(QRectF(10.6, 8.0, 5.0, 5.0));
        cloud.addRect(QRectF(7.2, 10.4, 6.0, 3.0));
        p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(cloud.simplified());
        if (name == u"backup-none") {
            p.setPen(QPen(QColor(0, 0, 0, 120), 2.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(5, 5), QPointF(15, 15));
            p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(5, 5), QPointF(15, 15));
        } else if (name == u"backup-uploading") {
            p.setPen(QPen(Qt::white, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(QPointF(10.2, 15.6), QPointF(10.2, 9.8));
            p.drawLine(QPointF(8.4, 11.6), QPointF(10.2, 9.8));
            p.drawLine(QPointF(12.0, 11.6), QPointF(10.2, 9.8));
        } else {
            p.setPen(QPen(Qt::white, 1.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(10.2, 15.0), QPointF(10.2, 15.1));
        }
    } else if (name.startsWith(u"duration:")) {
        const QString text = name.mid(9);
        QFont font = QGuiApplication::font();
        font.setPointSizeF(font.pointSizeF() * 0.85);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics(font);
        canvas(metrics.horizontalAdvance(text) + 4, metrics.height() + 3);
        QPainter p(&image);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setFont(font);
        p.setPen(QColor(0, 0, 0, 110));
        p.drawText(QPointF(2, 2.8 + metrics.ascent()), text);
        p.setPen(Qt::white);
        p.drawText(QPointF(2, 2 + metrics.ascent()), text);
    }
    return image;
}

} // namespace ncp::ui::PhotoGridBadges
