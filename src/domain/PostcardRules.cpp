// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/Postcard.swift.

#include "PostcardRules.h"

#include <QCoreApplication>

#include <algorithm>

namespace ncp::domain {

QString postcardStyleName(PostcardStyle style)
{
    switch (style) {
    case PostcardStyle::Classic:
        return QStringLiteral("classic");
    case PostcardStyle::EdgeToEdge:
        return QStringLiteral("edgeToEdge");
    case PostcardStyle::Airmail:
        return QStringLiteral("airmail");
    case PostcardStyle::Vintage:
        return QStringLiteral("vintage");
    }
    return QStringLiteral("classic");
}

PostcardStyle postcardStyleFromName(const QString &name)
{
    if (name == u"edgeToEdge")
        return PostcardStyle::EdgeToEdge;
    if (name == u"airmail")
        return PostcardStyle::Airmail;
    if (name == u"vintage")
        return PostcardStyle::Vintage;
    return PostcardStyle::Classic;
}

QString postcardStyleTitle(PostcardStyle style)
{
    switch (style) {
    case PostcardStyle::Classic:
        return QCoreApplication::translate("Postcard", "Classic", "Postcard style: the photo with a white border.");
    case PostcardStyle::EdgeToEdge:
        return QCoreApplication::translate("Postcard", "Edge to Edge", "Postcard style: the photo fills the whole front.");
    case PostcardStyle::Airmail:
        return QCoreApplication::translate("Postcard", "Airmail", "Postcard style: red and blue airmail stripes.");
    case PostcardStyle::Vintage:
        return QCoreApplication::translate("Postcard", "Vintage", "Postcard style: cream scalloped border, faded colours.");
    }
    return {};
}

QString PostcardContent::headingText()
{
    return QCoreApplication::translate("Postcard", "POSTCARD", "Heading on the back of a postcard, in capitals.");
}

QString PostcardContent::toLabel()
{
    return QCoreApplication::translate("Postcard", "To:", "Label before the recipient's name on the back of a postcard.");
}

QString PostcardContent::defaultGreeting(const QString &place)
{
    const QString trimmed = place.trimmed();
    if (trimmed.isEmpty())
        return {};
    return QCoreApplication::translate("Postcard", "Greetings from %1", "Lettering on the front of a postcard; %1 is a place.")
        .arg(trimmed);
}

QString PostcardContent::printedMessage(const QString &message)
{
    QStringList lines = message.trimmed().split(u'\n');
    for (auto &line : lines) {
        if (line.endsWith(u'\r'))
            line.chop(1);
    }
    if (lines.size() > maximumMessageLines)
        lines = lines.mid(0, maximumMessageLines);
    const QString text = lines.join(u'\n');
    if (text.size() <= maximumMessageLength)
        return text;
    // Cut at the last space before the limit, so no word is cut in half.
    QString head = text.left(maximumMessageLength - 1);
    for (qsizetype i = head.size() - 1; i >= 0; --i) {
        if (head[i].isSpace()) {
            head = head.left(i);
            break;
        }
    }
    return head.trimmed() + QStringLiteral("…");
}

PostcardLayout PostcardLayout::forPhoto(double photoAspectRatio)
{
    return PostcardLayout(photoAspectRatio < 0.95 ? QSizeF(1200, 1800) : QSizeF(1800, 1200));
}

PostcardLayout::PostcardLayout(const QSizeF &size)
    : m_size(size)
{
}

double PostcardLayout::borderWidth(PostcardStyle style) const
{
    switch (style) {
    case PostcardStyle::Classic:
        return shortSide() * 0.045;
    case PostcardStyle::EdgeToEdge:
        return 0;
    case PostcardStyle::Airmail:
        return shortSide() * 0.07;
    case PostcardStyle::Vintage:
        return shortSide() * 0.06;
    }
    return 0;
}

QRectF PostcardLayout::photoRect(PostcardStyle style) const
{
    const double border = borderWidth(style);
    return bounds().adjusted(border, border, -border, -border);
}

QRectF PostcardLayout::greetingRect(PostcardStyle style) const
{
    const QRectF photo = photoRect(style);
    const double margin = shortSide() * 0.05;
    const double height = photo.height() * 0.26;
    return QRectF(photo.left() + margin, photo.bottom() - margin - height, photo.width() - 2 * margin, height);
}

QRectF PostcardLayout::stampRect() const
{
    const double width = shortSide() * 0.17;
    const double height = width * 1.2;
    return QRectF(m_size.width() - backMargin() - width, backMargin(), width, height);
}

QPointF PostcardLayout::postmarkCenter() const
{
    const QRectF stamp = stampRect();
    return QPointF(stamp.left() - postmarkRadius() * 0.4, stamp.bottom() - shortSide() * 0.025);
}

QRectF PostcardLayout::headingRect() const
{
    const double height = shortSide() * 0.05;
    if (isPortrait())
        return QRectF(backMargin(), backMargin(), stampRect().left() - postmarkRadius() * 1.3 - backMargin(), height);
    return QRectF(backMargin(), backMargin(), m_size.width() / 2 - backMargin(), height);
}

QLineF PostcardLayout::divider() const
{
    if (isPortrait()) {
        const double y = m_size.height() * 0.66;
        return QLineF(backMargin(), y, m_size.width() - backMargin(), y);
    }
    const double x = m_size.width() * 0.56;
    return QLineF(x, stampRect().bottom() * 0.6, x, m_size.height() - backMargin());
}

QRectF PostcardLayout::messageRect() const
{
    const double top = headingRect().bottom() + shortSide() * 0.04;
    if (isPortrait()) {
        const double bottom = divider().p1().y() - shortSide() * 0.04;
        const double below = std::max(stampRect().bottom(), postmarkCenter().y() + postmarkRadius()) + shortSide() * 0.04;
        const double y = std::max(top, below);
        return QRectF(backMargin(), y, m_size.width() - 2 * backMargin(), std::max(0.0, bottom - y));
    }
    const double right = divider().p1().x() - shortSide() * 0.05;
    return QRectF(backMargin(), top, right - backMargin(), m_size.height() - backMargin() - top);
}

QList<QLineF> PostcardLayout::addressLines() const
{
    constexpr int count = 3;
    double left = 0;
    double top = 0;
    const double right = m_size.width() - backMargin();
    const double bottom = m_size.height() - backMargin() - shortSide() * 0.04;
    if (isPortrait()) {
        left = backMargin();
        top = divider().p1().y() + shortSide() * 0.12;
    } else {
        left = divider().p1().x() + shortSide() * 0.05;
        top = std::max(stampRect().bottom(), postmarkCenter().y() + postmarkRadius()) + shortSide() * 0.12;
    }
    const double step = (bottom - top) / (count - 1);
    QList<QLineF> lines;
    for (int index = 0; index < count; ++index) {
        const double y = top + index * step;
        lines.append(QLineF(left, y, right, y));
    }
    return lines;
}

namespace PostcardFiles {

QString sanitized(const QString &text)
{
    static const QString forbidden = QStringLiteral("/\\:*?\"<>|");
    QString cleaned;
    cleaned.reserve(text.size());
    for (const QChar c : text)
        cleaned.append(forbidden.contains(c) || c.category() == QChar::Other_Control || c == u'\n' || c == u'\r' ? QChar(u' ') : c);
    QString collapsed = cleaned.simplified();
    qsizetype start = 0;
    qsizetype end = collapsed.size();
    while (start < end && (collapsed[start] == u'.' || collapsed[start] == u' '))
        ++start;
    while (end > start && (collapsed[end - 1] == u'.' || collapsed[end - 1] == u' '))
        --end;
    return collapsed.mid(start, end - start).left(60).trimmed();
}

QString folderName(const QDateTime &date, const QString &place, int attempt, const CalendarContext &calendar)
{
    const QDate day = calendar.inZone(date).date();
    QString name = sanitized(place);
    if (name.isEmpty())
        name = QCoreApplication::translate("Postcard", "Postcard", "Name of the folder a sent postcard is kept in, after its date.");
    const QString base = day.toString(QStringLiteral("yyyy-MM-dd")) + u' ' + name;
    return attempt > 1 ? base + u' ' + QString::number(attempt) : base;
}

QString frontFileName()
{
    return QCoreApplication::translate("Postcard", "1 Front.jpg", "File name of a postcard's front. Keep the number and .jpg.");
}

QString backFileName()
{
    return QCoreApplication::translate("Postcard", "2 Back.jpg", "File name of a postcard's back. Keep the number and .jpg.");
}

} // namespace PostcardFiles

} // namespace ncp::domain
