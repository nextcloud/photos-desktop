// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CollageImageStore.h"

#include <QAtomicInteger>
#include <QQmlEngine>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
const QString prefix = u"image://delight/"_s;
QAtomicInteger<quint64> counter;
} // namespace

CollageImageStore::CollageImageStore()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QMutex &CollageImageStore::mutex()
{
    static QMutex instance;
    return instance;
}

QHash<QString, QImage> &CollageImageStore::images()
{
    static QHash<QString, QImage> instance;
    return instance;
}

QImage CollageImageStore::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    QImage result;
    {
        QMutexLocker lock(&mutex());
        result = images().value(id);
    }
    if (size)
        *size = result.size();
    if (!result.isNull() && requestedSize.isValid() && (requestedSize.width() < result.width() || requestedSize.height() < result.height()))
        result = result.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return result;
}

void CollageImageStore::installFor(QObject *context)
{
    auto *engine = qmlEngine(context);
    if (engine && !engine->imageProvider(u"delight"_s))
        engine->addImageProvider(u"delight"_s, new CollageImageStore);
}

QString CollageImageStore::put(const QImage &image, const QString &owner, const QString &previous)
{
    const QString key = owner + u'-' + QString::number(++counter);
    QMutexLocker lock(&mutex());
    if (previous.startsWith(prefix))
        images().remove(previous.mid(prefix.size()));
    images().insert(key, image);
    return prefix + key;
}

void CollageImageStore::remove(const QString &url)
{
    if (!url.startsWith(prefix))
        return;
    QMutexLocker lock(&mutex());
    images().remove(url.mid(prefix.size()));
}

QImage CollageImageStore::image(const QString &url)
{
    if (!url.startsWith(prefix))
        return {};
    QMutexLocker lock(&mutex());
    return images().value(url.mid(prefix.size()));
}

} // namespace ncp::ui
