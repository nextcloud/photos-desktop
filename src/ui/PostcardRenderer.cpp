// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosMedia/PostcardRenderer.swift (layout in PhotosDomain/Postcard.swift).

#include "PostcardRenderer.h"

#include <QFontDatabase>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::ui::PostcardRenderer {

namespace {

const QColor paper(u"#fbf6ec"_s);
const QColor ink(u"#1f3f8f"_s);
const QColor airmailRed(u"#c8302c"_s);
const QColor airmailBlue(u"#23408e"_s);
const QColor cream(u"#f2e6cc"_s);

QString firstAvailable(const QStringList &families, const QString &fallback = {})
{
    const QStringList installed = QFontDatabase::families();
    for (const auto &family : families) {
        if (installed.contains(family))
            return family;
    }
    return fallback;
}

/// Draws `photo` filling `target` (aspect fill, centred).
void fill(QPainter &painter, const QImage &photo, const QRectF &target)
{
    if (photo.isNull()) {
        painter.fillRect(target, QColor(u"#9aa7b0"_s));
        return;
    }
    const double scale = std::max(target.width() / photo.width(), target.height() / photo.height());
    const QSizeF shown(target.width() / scale, target.height() / scale);
    const QRectF source((photo.width() - shown.width()) / 2, (photo.height() - shown.height()) / 2, shown.width(), shown.height());
    painter.drawImage(target, photo, source);
}

/// Red, white and blue diagonal stripes in the band between `outer` and `inner`.
void airmailBand(QPainter &painter, const QRectF &outer, double width)
{
    QPainterPath band;
    band.addRect(outer);
    band.addRect(outer.adjusted(width, width, -width, -width));
    band.setFillRule(Qt::OddEvenFill);
    painter.save();
    painter.setClipPath(band);
    painter.fillRect(outer, Qt::white);
    const double step = width * 1.6;
    const double extent = outer.width() + outer.height();
    int index = 0;
    for (double x = -outer.height(); x < extent; x += step, ++index) {
        if (index % 2 == 1)
            continue;
        QPolygonF stripe;
        stripe << QPointF(outer.left() + x, outer.top()) << QPointF(outer.left() + x + step, outer.top())
               << QPointF(outer.left() + x + step + outer.height(), outer.bottom()) << QPointF(outer.left() + x + outer.height(), outer.bottom());
        painter.setPen(Qt::NoPen);
        painter.setBrush(index % 4 == 0 ? airmailRed : airmailBlue);
        painter.drawPolygon(stripe);
    }
    painter.restore();
}

/// Scalloped (deckled) edge: bites of `background` along the card's edges.
void scallops(QPainter &painter, const QRectF &card, double radius, const QColor &background)
{
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(background);
    const double step = radius * 2.2;
    for (double x = card.left(); x <= card.right() + step; x += step) {
        painter.drawEllipse(QPointF(x, card.top()), radius, radius);
        painter.drawEllipse(QPointF(x, card.bottom()), radius, radius);
    }
    for (double y = card.top(); y <= card.bottom() + step; y += step) {
        painter.drawEllipse(QPointF(card.left(), y), radius, radius);
        painter.drawEllipse(QPointF(card.right(), y), radius, radius);
    }
    painter.restore();
}

/// The largest font size from `range` at which `text` fits `rect` when wrapped.
QFont fitted(QFont font, const QString &text, const QRectF &rect, double minimum, double maximum, int flags)
{
    for (double size = maximum; size >= minimum; size -= std::max(1.0, maximum / 60)) {
        font.setPixelSize(int(size));
        const QRectF bounds = QFontMetricsF(font).boundingRect(rect, flags, text);
        if (bounds.height() <= rect.height() && bounds.width() <= rect.width() + 0.5)
            return font;
    }
    font.setPixelSize(int(minimum));
    return font;
}

void drawStampDesign(QPainter &painter, const QString &design, const QRectF &rect, const QImage &photo)
{
    if (design == u"photo" || design.isEmpty()) {
        fill(painter, photo, rect);
        return;
    }
    const QHash<QString, QColor> backgrounds{{u"heart"_s, QColor(u"#f6d5d8"_s)},
                                             {u"mountain"_s, QColor(u"#d5e8f6"_s)},
                                             {u"wave"_s, QColor(u"#cdeef0"_s)},
                                             {u"star"_s, QColor(u"#1f3f8f"_s)}};
    painter.fillRect(rect, backgrounds.value(design, QColor(u"#eeeeee"_s)));
    painter.save();
    painter.setPen(Qt::NoPen);
    const QPointF c = rect.center();
    const double s = std::min(rect.width(), rect.height()) * 0.36;
    if (design == u"heart") {
        QPainterPath heart;
        heart.moveTo(c.x(), c.y() + s * 0.9);
        heart.cubicTo(c.x() - s * 1.4, c.y() - s * 0.1, c.x() - s * 0.6, c.y() - s * 1.2, c.x(), c.y() - s * 0.4);
        heart.cubicTo(c.x() + s * 0.6, c.y() - s * 1.2, c.x() + s * 1.4, c.y() - s * 0.1, c.x(), c.y() + s * 0.9);
        painter.setBrush(QColor(u"#d33a4a"_s));
        painter.drawPath(heart);
    } else if (design == u"mountain") {
        QPolygonF mountain;
        mountain << QPointF(rect.left(), rect.bottom()) << QPointF(c.x() - s * 0.4, c.y() - s * 0.6)
                 << QPointF(c.x() + s * 0.1, c.y()) << QPointF(c.x() + s * 0.6, c.y() - s * 0.9) << QPointF(rect.right(), rect.bottom());
        painter.setBrush(QColor(u"#2f6b4f"_s));
        painter.drawPolygon(mountain);
        painter.setBrush(QColor(u"#f2b233"_s));
        painter.drawEllipse(QPointF(rect.left() + rect.width() * 0.25, rect.top() + rect.height() * 0.25), s * 0.3, s * 0.3);
    } else if (design == u"wave") {
        QPainterPath wave;
        wave.moveTo(rect.left(), c.y());
        for (int i = 0; i < 4; ++i) {
            const double x = rect.left() + rect.width() * i / 4;
            wave.quadTo(x + rect.width() / 8, c.y() - s * 0.6, x + rect.width() / 4, c.y());
        }
        wave.lineTo(rect.bottomRight());
        wave.lineTo(rect.bottomLeft());
        wave.closeSubpath();
        painter.setBrush(QColor(u"#1c7fa6"_s));
        painter.drawPath(wave);
    } else {
        QPolygonF star;
        for (int i = 0; i < 10; ++i) {
            const double r = i % 2 == 0 ? s : s * 0.42;
            const double angle = -M_PI / 2 + i * M_PI / 5;
            star << QPointF(c.x() + r * std::cos(angle), c.y() + r * std::sin(angle));
        }
        painter.setBrush(QColor(u"#f2c94c"_s));
        painter.drawPolygon(star);
    }
    painter.restore();
}

} // namespace

QStringList stampDesigns()
{
    return {u"photo"_s, u"heart"_s, u"mountain"_s, u"wave"_s, u"star"_s};
}

QString handwritingFamily()
{
    return firstAvailable({u"Bradley Hand"_s, u"Noteworthy"_s, u"Segoe Print"_s, u"Ink Free"_s, u"Comic Neue"_s,
                           u"Purisa"_s, u"Comic Sans MS"_s},
                          QFont().family());
}

QImage front(const QImage &photo, const domain::PostcardContent &content, const domain::PostcardLayout &layout)
{
    using domain::PostcardStyle;
    const QSizeF size = layout.size();
    QImage image(size.toSize(), QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    const QRectF card(QPointF(0, 0), size);
    const QRectF photoRect = layout.photoRect(content.style);

    switch (content.style) {
    case PostcardStyle::Classic:
    case PostcardStyle::EdgeToEdge:
        break;
    case PostcardStyle::Airmail:
        airmailBand(painter, card, layout.airmailStripeWidth());
        break;
    case PostcardStyle::Vintage:
        painter.fillRect(card, cream);
        scallops(painter, card, layout.scallopRadius(), Qt::white);
        break;
    }
    fill(painter, photo, photoRect);
    if (content.style == PostcardStyle::Vintage) {
        // Warm, faded tones and a vignette.
        painter.save();
        painter.setClipRect(photoRect);
        painter.setCompositionMode(QPainter::CompositionMode_SoftLight);
        painter.fillRect(photoRect, QColor(255, 196, 120, 150));
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        painter.fillRect(photoRect, QColor(245, 232, 210, 55));
        QRadialGradient vignette(photoRect.center(), std::hypot(photoRect.width(), photoRect.height()) / 2);
        vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
        vignette.setColorAt(1.0, QColor(60, 35, 10, 120));
        painter.fillRect(photoRect, vignette);
        painter.restore();
    }

    const QString greeting = content.greeting.trimmed();
    if (!greeting.isEmpty()) {
        const QRectF rect = layout.greetingRect(content.style);
        QFont font(firstAvailable({u"Avenir Next Condensed"_s, u"Impact"_s, u"Arial Narrow"_s, u"DejaVu Sans Condensed"_s},
                                  QFont().family()));
        font.setWeight(QFont::Black);
        font.setStretch(QFont::Condensed);
        font = fitted(font, greeting, rect, rect.height() * 0.18, rect.height() * 0.62, Qt::AlignLeft | Qt::AlignBottom | Qt::TextWordWrap);
        painter.setFont(font);
        const int flags = Qt::AlignLeft | Qt::AlignBottom | Qt::TextWordWrap;
        for (int i = 3; i >= 1; --i) {
            painter.setPen(QColor(0, 0, 0, 40));
            painter.drawText(rect.translated(i * 1.5, i * 2), flags, greeting);
        }
        painter.setPen(Qt::white);
        painter.drawText(rect, flags, greeting);
    }
    painter.end();
    return image;
}

QImage back(const QImage &photo, const domain::PostcardContent &content, const domain::PostcardLayout &layout)
{
    const QSizeF size = layout.size();
    const double shortSide = std::min(size.width(), size.height());
    QImage image(size.toSize(), QImage::Format_RGB32);
    image.fill(paper);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    const QRectF card(QPointF(0, 0), size);
    if (content.style == domain::PostcardStyle::Airmail)
        airmailBand(painter, card, layout.airmailStripeWidth());

    // Heading and divider.
    QFont heading(firstAvailable({u"Didot"_s, u"Georgia"_s, u"Times New Roman"_s, u"DejaVu Serif"_s}, QFont().family()));
    heading.setPixelSize(int(layout.headingRect().height() * 0.8));
    heading.setLetterSpacing(QFont::PercentageSpacing, 130);
    painter.setFont(heading);
    painter.setPen(QColor(u"#5b4a3a"_s));
    painter.drawText(layout.headingRect(), Qt::AlignLeft | Qt::AlignVCenter, domain::PostcardContent::headingText());
    painter.setPen(QPen(QColor(u"#b9a993"_s), shortSide * 0.003));
    painter.drawLine(layout.divider());

    // The stamp: perforated, cut from the photo or one of the designs.
    const QRectF stamp = layout.stampRect();
    const double tooth = stamp.width() * 0.05;
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 30));
    painter.drawRect(stamp.translated(shortSide * 0.004, shortSide * 0.006));
    painter.setBrush(Qt::white);
    painter.drawRect(stamp);
    painter.setBrush(paper);
    for (double x = stamp.left() + tooth; x < stamp.right(); x += tooth * 2.4) {
        painter.drawEllipse(QPointF(x, stamp.top()), tooth * 0.7, tooth * 0.7);
        painter.drawEllipse(QPointF(x, stamp.bottom()), tooth * 0.7, tooth * 0.7);
    }
    for (double y = stamp.top() + tooth; y < stamp.bottom(); y += tooth * 2.4) {
        painter.drawEllipse(QPointF(stamp.left(), y), tooth * 0.7, tooth * 0.7);
        painter.drawEllipse(QPointF(stamp.right(), y), tooth * 0.7, tooth * 0.7);
    }
    drawStampDesign(painter, content.stamp, stamp.adjusted(tooth * 1.6, tooth * 1.6, -tooth * 1.6, -tooth * 1.6), photo);

    // The postmark, tilted, with wavy cancellation lines.
    const QPointF center = layout.postmarkCenter();
    const double radius = layout.postmarkRadius();
    painter.save();
    painter.translate(center);
    painter.rotate(-14);
    const QColor postmarkInk(40, 40, 60, 170);
    painter.setPen(QPen(postmarkInk, shortSide * 0.004));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(QPointF(0, 0), radius, radius);
    painter.drawEllipse(QPointF(0, 0), radius * 0.78, radius * 0.78);
    QFont mark(QFont().family());
    mark.setWeight(QFont::Bold);
    mark.setPixelSize(int(radius * 0.22));
    painter.setFont(mark);
    const QString place = content.place.trimmed().isEmpty() ? domain::PostcardContent::headingText() : content.place.trimmed().toUpper();
    const QFontMetricsF metrics(mark);
    painter.drawText(QRectF(-radius * 0.75, -radius * 0.55, radius * 1.5, radius * 0.4), Qt::AlignCenter,
                     metrics.elidedText(place, Qt::ElideRight, radius * 1.5));
    painter.drawText(QRectF(-radius * 0.75, -radius * 0.12, radius * 1.5, radius * 0.4), Qt::AlignCenter,
                     QLocale().toString(content.date.date(), QLocale::ShortFormat));
    for (int i = -1; i <= 1; ++i) {
        QPainterPath wave;
        const double y = i * radius * 0.32;
        wave.moveTo(radius * 1.05, y);
        for (int j = 0; j < 4; ++j)
            wave.quadTo(radius * (1.25 + j * 0.45), y + (j % 2 ? radius * 0.12 : -radius * 0.12), radius * (1.5 + j * 0.45), y);
        painter.drawPath(wave);
    }
    painter.restore();

    // The message in handwriting, as large as fits.
    const QString message = domain::PostcardContent::printedMessage(content.message);
    if (!message.isEmpty()) {
        QFont hand(handwritingFamily());
        const int flags = Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap;
        hand = fitted(hand, message, layout.messageRect(), layout.minimumMessageFont(), layout.maximumMessageFont(), flags);
        painter.setFont(hand);
        painter.setPen(ink);
        painter.drawText(layout.messageRect(), flags, message);
    }

    // The address lines, "To:" and the name on the first one.
    const auto lines = layout.addressLines();
    painter.setPen(QPen(QColor(u"#b9a993"_s), shortSide * 0.0025));
    for (const auto &line : lines)
        painter.drawLine(line);
    if (!lines.isEmpty()) {
        const QLineF first = lines.first();
        QFont label(QFont().family());
        label.setPixelSize(int(shortSide * 0.03));
        painter.setFont(label);
        painter.setPen(QColor(u"#5b4a3a"_s));
        const QString to = domain::PostcardContent::toLabel();
        const double labelWidth = QFontMetricsF(label).horizontalAdvance(to + u' ');
        painter.drawText(QPointF(first.p1().x(), first.p1().y() - shortSide * 0.012), to);
        if (!content.recipient.trimmed().isEmpty()) {
            QFont hand(handwritingFamily());
            hand.setPixelSize(int(shortSide * 0.05));
            painter.setFont(hand);
            painter.setPen(ink);
            painter.drawText(QPointF(first.p1().x() + labelWidth, first.p1().y() - shortSide * 0.012),
                             QFontMetricsF(hand).elidedText(content.recipient.trimmed(), Qt::ElideRight, first.length() - labelWidth));
        }
    }
    painter.end();
    return image;
}

} // namespace ncp::ui::PostcardRenderer
