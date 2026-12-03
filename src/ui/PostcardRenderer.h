// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Draws both sides of a postcard (Apple §16.7.1, Apple `PostcardRenderer`) with QPainter, at the size of
// `domain::PostcardLayout` (1800 × 1200 px, upright for upright photos): the front in one of four styles with the
// optional "Greetings from" lettering, the back with the heading, the handwritten message, a perforated stamp, a
// postmark with place and date and the "To:" line. Thread-safe (pure function of its input), so it runs off the GUI
// thread.

#pragma once

#include "domain/PostcardRules.h"

#include <QImage>

namespace ncp::ui {

namespace PostcardRenderer {
/// The designs a stamp can have; `photo` cuts it from the card's photo.
QStringList stampDesigns();
QImage front(const QImage &photo, const domain::PostcardContent &content, const domain::PostcardLayout &layout);
QImage back(const QImage &photo, const domain::PostcardContent &content, const domain::PostcardLayout &layout);
/// The handwriting font family available here (Bradley Hand, Noteworthy, Segoe Print, Ink Free…).
QString handwritingFamily();
} // namespace PostcardRenderer

} // namespace ncp::ui
