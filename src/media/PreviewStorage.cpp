// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PreviewStorage.h"

#include <QBuffer>
#include <QImageReader>
#include <QImageWriter>

namespace ncp::media::PreviewStorage {

bool canEncodeWebP()
{
    static const bool available = QImageWriter::supportedImageFormats().contains("webp");
    return available;
}

static QByteArray encode(const QImage &image, const char *format, int quality)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(quality);
    if (!writer.write(image))
        return {};
    return bytes;
}

QByteArray encodeForDisk(const QByteArray &data)
{
    // Only JPEG and PNG previews are worth re-encoding; WebP, GIF and anything unknown stay as they are.
    const bool jpeg = data.startsWith("\xFF\xD8\xFF");
    const bool png = data.startsWith("\x89PNG");
    if (!canEncodeWebP() || (!jpeg && !png))
        return data;
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull())
        return data;
    // A PNG with transparency keeps it (WebP has alpha); its quality setting is lossy like the JPEG's.
    const QByteArray webp = encode(image, "webp", webpQuality);
    return !webp.isEmpty() && webp.size() < data.size() ? webp : data;
}

QByteArray encodeImage(const QImage &image)
{
    if (canEncodeWebP()) {
        const QByteArray webp = encode(image, "webp", webpQuality);
        if (!webp.isEmpty())
            return webp;
    }
    return encode(image, "jpeg", 85);
}

} // namespace ncp::media::PreviewStorage
