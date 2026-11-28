// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosAppUI/Extras/CollageEditor.swift (CollageFormat.printSize).

#include "CollagePrint.h"

#include <QLocale>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain::CollagePrint {

QSizeF pageSize(const QString &format)
{
    if (format == u"portrait")
        return {576, 720};
    if (format == u"landscape")
        return {648, 432};
    if (format == u"story")
        return {324, 576};
    return {576, 576};
}

QString pageLabel(const QString &format)
{
    const QSizeF page = pageSize(format);
    const QLocale locale;
    return locale.toString(page.width() / 72, 'g', 3) + u" × "_s + locale.toString(page.height() / 72, 'g', 3) + u" in"_s;
}

QRectF placement(const QSizeF &canvas, const QRectF &area)
{
    if (canvas.isEmpty() || area.isEmpty())
        return area;
    const double scale = std::min(area.width() / canvas.width(), area.height() / canvas.height());
    const QSizeF size = canvas * scale;
    return {area.x() + (area.width() - size.width()) / 2, area.y() + (area.height() - size.height()) / 2, size.width(), size.height()};
}

} // namespace ncp::domain::CollagePrint
