// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: a collage or card as a one-page PDF at print size (Apple §15.8.3, Apple §15.8.3), written with
// QPdfWriter: the page is exactly the print size (no margins), the drawing is vector (text stays text) with the
// pictures at the resolution they come in. Thread-safe (no GUI objects); for a worker thread.

#pragma once

#include <QPainter>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <functional>

namespace ncp::media::CollagePdf {

/// Draws the page: `page` is the whole page in the painter's coordinates (device pixels at `resolution` dpi).
using Draw = std::function<void(QPainter &painter, const QRectF &page)>;

/// Writes a one-page PDF of `pagePoints` (1/72 in) to `path`; false when it cannot be written.
bool write(const QString &path, const QSizeF &pagePoints, const QString &title, const Draw &draw, int resolution = 300);

} // namespace ncp::media::CollagePdf
