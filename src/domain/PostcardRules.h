// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Postcards (Apple §16.7.1, Apple §16.7.1): the four front styles, what the card says, where everything goes on both
// sides (pure geometry, 6 × 4 in at 300 dpi), and the names of what a sent card leaves in the user's files.
// Ported from photos-apple: PhotosDomain/Postcard.swift.

#pragma once

#include <QDateTime>
#include <QLineF>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include "DateText.h"

namespace ncp::domain {

/// How the front of a postcard frames the photo.
enum class PostcardStyle {
    /// A white border, as a print from the corner shop.
    Classic,
    /// The photo to the edges, with room for the "Greetings from" lettering.
    EdgeToEdge,
    /// Red and blue airmail stripes around a white border.
    Airmail,
    /// A cream border with scalloped edges and warm, faded colours.
    Vintage
};

QString postcardStyleName(PostcardStyle style);
PostcardStyle postcardStyleFromName(const QString &name);
QString postcardStyleTitle(PostcardStyle style);

/// What a postcard says. Everything is optional except the photo, which the renderer gets on its own.
struct PostcardContent
{
    PostcardStyle style = PostcardStyle::Classic;
    /// The handwritten message on the back.
    QString message;
    /// "To" on the address side: a name, not an address (the card is sent as a link or a picture).
    QString recipient;
    /// "Greetings from …" lettering on the front; empty for none.
    QString greeting;
    /// The postmark: where and when the photo was taken (the place may be empty).
    QString place;
    QDateTime date;
    /// The stamp's design (`photo`, `heart`, `mountain`, `wave`, `star`); the Apple app cuts it from the photo.
    QString stamp = QStringLiteral("photo");

    /// The longest message that still reads well in the handwriting at the smallest size.
    static constexpr int maximumMessageLength = 400;
    static constexpr int maximumMessageLines = 12;
    static QString headingText();
    static QString toLabel();
    /// "Greetings from Lisbon", or empty without a place.
    static QString defaultGreeting(const QString &place);
    /// The message as it is printed: trimmed, at most `maximumMessageLength` characters, at most 12 lines.
    static QString printedMessage(const QString &message);
};

/// Where everything goes on a postcard, in pixels with the origin at the top left. Both sides have the same size, so
/// the card can be flipped in place.
class PostcardLayout
{
public:
    /// A card for a photo of this aspect ratio (width / height): 6 × 4 inches at 300 dpi, upright for upright photos.
    static PostcardLayout forPhoto(double photoAspectRatio);
    explicit PostcardLayout(const QSizeF &size);

    QSizeF size() const { return m_size; }
    bool isPortrait() const { return m_size.height() > m_size.width(); }

    // Front
    double borderWidth(PostcardStyle style) const;
    QRectF photoRect(PostcardStyle style) const;
    double airmailStripeWidth() const { return shortSide() * 0.035; }
    QRectF greetingRect(PostcardStyle style) const;
    double scallopRadius() const { return shortSide() * 0.012; }

    // Back
    double backMargin() const { return shortSide() * 0.06; }
    QRectF stampRect() const;
    QPointF postmarkCenter() const;
    double postmarkRadius() const { return shortSide() * 0.095; }
    QRectF headingRect() const;
    /// The line between message and address (vertical in landscape, horizontal in portrait).
    QLineF divider() const;
    QRectF messageRect() const;
    /// The address lines, top to bottom; the first one carries "To:" and the name.
    QList<QLineF> addressLines() const;
    double minimumMessageFont() const { return shortSide() * 0.038; }
    double maximumMessageFont() const { return shortSide() * 0.068; }

    bool operator==(const PostcardLayout &) const = default;

private:
    double shortSide() const { return std::min(m_size.width(), m_size.height()); }
    QRectF bounds() const { return QRectF(QPointF(0, 0), m_size); }
    QSizeF m_size;
};

/// Names of what a sent postcard leaves in the user's files: `/Postcards/<day> <place>/` with the two sides. The
/// folder `/Postcards` holds a `.nomedia` file, so the cards stay out of the timeline.
namespace PostcardFiles {
inline const QString rootFolder = QStringLiteral("/Postcards");
/// "2026-11-25 Lisbon", or "2026-11-25 Postcard" without a place; characters that cannot be in a file name are
/// replaced. `attempt` > 1 adds a number for a name that is taken.
QString folderName(const QDateTime &date, const QString &place, int attempt = 1, const CalendarContext &calendar = {});
/// The file names of the two sides; numbered, so the public page lists the front first.
QString frontFileName();
QString backFileName();
/// A place as part of a file name: no slashes, colons or control characters, at most 60 characters.
QString sanitized(const QString &text);
} // namespace PostcardFiles

} // namespace ncp::domain
