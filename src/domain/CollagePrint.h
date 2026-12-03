// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: the print page of a collage or card (Apple §15.8.3, Apple §15.8.3): the one-page PDF has a print size
// of the collage's shape — 8 × 8 in (square), 8 × 10 in (portrait 4:5), 9 × 6 in (landscape 3:2), 4.5 × 8 in (story
// 9:16) — and the collage is placed as large as it fits, centred. Pure, so it is unit-tested.
// Ported from photos-apple: PhotosAppUI/Extras/CollageEditor.swift (CollageFormat.printSize).

#pragma once

#include <QRectF>
#include <QSizeF>
#include <QString>

namespace ncp::domain::CollagePrint {

/// The page in points (1/72 in) for a collage format (`square`, `portrait`, `landscape`, `story`); square otherwise.
QSizeF pageSize(const QString &format);
/// The page in inches, for the label of the export menu ("8 × 10 in").
QString pageLabel(const QString &format);
/// Where a canvas of `canvas` (any unit) goes on an area of `area`: as large as fits, centred.
QRectF placement(const QSizeF &canvas, const QRectF &area);

} // namespace ncp::domain::CollagePrint
