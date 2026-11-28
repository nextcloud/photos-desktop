// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CollagePdf.h"

#include <QFile>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>

namespace ncp::media::CollagePdf {

bool write(const QString &path, const QSizeF &pagePoints, const QString &title, const Draw &draw, int resolution)
{
    if (pagePoints.isEmpty())
        return false;
    {
        QPdfWriter writer(path);
        writer.setTitle(title);
        writer.setCreator(QStringLiteral("Nextcloud Photos"));
        writer.setResolution(resolution);
        const QPageSize size(pagePoints, QPageSize::Point, QString(), QPageSize::ExactMatch);
        if (!writer.setPageLayout(QPageLayout(size, QPageLayout::Portrait, QMarginsF(0, 0, 0, 0), QPageLayout::Point)))
            return false;
        QPainter painter;
        if (!painter.begin(&writer))
            return false;
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
        const QRectF page(0, 0, pagePoints.width() * resolution / 72.0, pagePoints.height() * resolution / 72.0);
        draw(painter, page);
        if (!painter.end())
            return false;
    }
    QFile file(path);
    return file.exists() && file.size() > 0;
}

} // namespace ncp::media::CollagePdf
