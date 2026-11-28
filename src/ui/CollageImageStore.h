// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Pictures the app draws itself (collage and postcard previews, sticker cut-outs) handed to QML as
// `image://delight/<key>`: a small thread-safe map of rendered images and the image provider that serves it. Each
// model puts its newest rendering under a fresh key and removes the old one.

#pragma once

#include <QHash>
#include <QImage>
#include <QMutex>
#include <QQuickImageProvider>

class QObject;

namespace ncp::ui {

class CollageImageStore : public QQuickImageProvider
{
public:
    CollageImageStore();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

    /// Makes sure the engine of `context` (a QML-created object) serves `image://delight/`.
    static void installFor(QObject *context);
    /// Keeps an image and returns its URL; `previous` (an earlier URL of the same owner) is dropped.
    static QString put(const QImage &image, const QString &owner, const QString &previous = {});
    static void remove(const QString &url);
    static QImage image(const QString &url);

private:
    static QMutex &mutex();
    static QHash<QString, QImage> &images();
};

} // namespace ncp::ui
