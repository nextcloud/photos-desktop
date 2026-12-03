// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Renders the app icon (an SVG) to square PNGs with Qt's own SVG renderer, at build time: the hicolor sizes for Linux
// (SPEC §13.7) and the MSIX logos for Windows. Usage: ncp-render-icon <input.svg> <output.png> <size> [<padding %>]

#include <QCoreApplication>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

#include <cstdio>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.size() < 4) {
        std::fputs("usage: ncp-render-icon <input.svg> <output.png> <size> [<padding %>]\n", stderr);
        return 2;
    }
    bool ok = false;
    const int size = arguments.at(3).toInt(&ok);
    if (!ok || size <= 0 || size > 4096) {
        std::fputs("ncp-render-icon: bad size\n", stderr);
        return 2;
    }
    const double padding = arguments.size() > 4 ? arguments.at(4).toDouble() / 100.0 : 0.0;
    QSvgRenderer renderer(arguments.at(1));
    if (!renderer.isValid()) {
        std::fprintf(stderr, "ncp-render-icon: cannot read %s\n", qPrintable(arguments.at(1)));
        return 1;
    }
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        const double inset = size * padding;
        renderer.render(&painter, QRectF(inset, inset, size - 2 * inset, size - 2 * inset));
    }
    if (!image.save(arguments.at(2), "PNG")) {
        std::fprintf(stderr, "ncp-render-icon: cannot write %s\n", qPrintable(arguments.at(2)));
        return 1;
    }
    return 0;
}
