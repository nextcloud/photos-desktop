// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditFiles.h"

#include <QBuffer>
#include <QColorSpace>
#include <QFileInfo>
#include <QImageWriter>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::edit::files {

bool canRewrite(const QString &fileName)
{
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    return suffix == u"jpg" || suffix == u"jpeg" || suffix == u"png";
}

namespace {
struct Segment
{
    int marker = 0;
    qsizetype start = 0; // of the marker
    qsizetype length = 0; // marker + length field + payload
};

/// The marker segments before the image data.
std::vector<Segment> segments(const QByteArray &jpeg)
{
    std::vector<Segment> list;
    if (jpeg.size() < 4 || uchar(jpeg[0]) != 0xFF || uchar(jpeg[1]) != 0xD8)
        return list;
    qsizetype pos = 2;
    while (pos + 4 <= jpeg.size()) {
        if (uchar(jpeg[pos]) != 0xFF)
            break;
        const int marker = uchar(jpeg[pos + 1]);
        if (marker == 0xDA || marker == 0xD9) // start of scan / end of image
            break;
        const qsizetype length = (qsizetype(uchar(jpeg[pos + 2])) << 8) | uchar(jpeg[pos + 3]);
        if (length < 2 || pos + 2 + length > jpeg.size())
            break;
        list.push_back({marker, pos, length + 2});
        pos += length + 2;
    }
    return list;
}

bool isExif(const QByteArray &jpeg, const Segment &segment)
{
    return segment.marker == 0xE1 && segment.length >= 10 && jpeg.mid(segment.start + 4, 6) == QByteArray("Exif\0\0", 6);
}

struct Tiff
{
    QByteArray &data;
    qsizetype base; // start of the TIFF header
    bool little;

    quint32 read(qsizetype offset, int bytes) const
    {
        quint32 value = 0;
        for (int i = 0; i < bytes; ++i) {
            const quint32 byte = uchar(data[base + offset + (little ? i : bytes - 1 - i)]);
            value |= byte << (8 * i);
        }
        return value;
    }
    void write(qsizetype offset, int bytes, quint32 value)
    {
        for (int i = 0; i < bytes; ++i)
            data[base + offset + (little ? i : bytes - 1 - i)] = char((value >> (8 * i)) & 0xFF);
    }
    bool inside(qsizetype offset, qsizetype bytes) const { return offset >= 0 && base + offset + bytes <= data.size(); }
};
} // namespace

bool resetOrientation(QByteArray &segment)
{
    // FF E1 len(2) "Exif\0\0" TIFF…
    if (segment.size() < 4 + 6 + 8)
        return false;
    Tiff tiff{segment, 10, segment.mid(10, 2) == "II"};
    if (!tiff.little && segment.mid(10, 2) != "MM")
        return false;
    const qsizetype ifd0 = tiff.read(4, 4);
    if (!tiff.inside(ifd0, 2))
        return false;
    const int count = int(tiff.read(ifd0, 2));
    if (!tiff.inside(ifd0 + 2, qsizetype(count) * 12 + 4))
        return false;
    bool found = false;
    for (int i = 0; i < count; ++i) {
        const qsizetype entry = ifd0 + 2 + qsizetype(i) * 12;
        if (tiff.read(entry, 2) == 0x0112 && tiff.read(entry + 2, 2) == 3) {
            tiff.write(entry + 8, 2, 1);
            found = true;
        }
    }
    // The embedded thumbnail (IFD1) shows the unedited picture: dropped.
    tiff.write(ifd0 + 2 + qsizetype(count) * 12, 4, 0);
    return found;
}

QByteArray exifSegment(const QByteArray &jpeg)
{
    for (const auto &segment : segments(jpeg)) {
        if (isExif(jpeg, segment)) {
            QByteArray copy = jpeg.mid(segment.start, segment.length);
            resetOrientation(copy);
            return copy;
        }
    }
    return {};
}

QByteArray withExif(const QByteArray &jpeg, const QByteArray &segment)
{
    if (segment.isEmpty())
        return jpeg;
    const auto list = segments(jpeg);
    if (jpeg.size() < 2)
        return jpeg;
    QByteArray result = jpeg;
    // Drop an Exif segment the encoder wrote; insert after SOI and a JFIF APP0.
    for (auto it = list.rbegin(); it != list.rend(); ++it) {
        if (isExif(jpeg, *it))
            result.remove(it->start, it->length);
    }
    qsizetype insertAt = 2;
    const auto after = segments(result);
    if (!after.empty() && after.front().marker == 0xE0)
        insertAt = after.front().start + after.front().length;
    result.insert(insertAt, segment);
    return result;
}

namespace {
bool isIcc(const QByteArray &jpeg, const Segment &segment)
{
    return segment.marker == 0xE2 && segment.length >= 16 &&
           jpeg.mid(segment.start + 4, 12) == QByteArray("ICC_PROFILE\0", 12);
}

/// The ICC profile of a JPEG as its APP2 segments (a large profile spans several), in order; empty when none.
QByteArray iccSegments(const QByteArray &jpeg)
{
    QByteArray result;
    for (const auto &segment : segments(jpeg)) {
        if (isIcc(jpeg, segment))
            result += jpeg.mid(segment.start, segment.length);
    }
    return result;
}

/// `icc` (APP2 segments) inserted after the leading APP0/APP1 segments of a JPEG that has no profile.
QByteArray withIcc(const QByteArray &jpeg, const QByteArray &icc)
{
    const auto list = segments(jpeg);
    if (icc.isEmpty() || jpeg.size() < 2 ||
        std::any_of(list.begin(), list.end(), [&](const Segment &s) { return isIcc(jpeg, s); }))
        return jpeg;
    qsizetype insertAt = 2;
    for (const auto &segment : list) {
        if (segment.marker != 0xE0 && segment.marker != 0xE1)
            break;
        insertAt = segment.start + segment.length;
    }
    QByteArray result = jpeg;
    result.insert(insertAt, icc);
    return result;
}
} // namespace

QByteArray encode(const QImage &image, const QString &format, const QByteArray &original)
{
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    const bool png = format.compare(u"png"_s, Qt::CaseInsensitive) == 0;
    QImageWriter writer(&buffer, png ? "png" : "jpeg");
    if (!png)
        writer.setQuality(92);
    // The writer embeds the picture's colour profile (EditRenderer::render keeps the original's).
    if (!writer.write(png ? image : image.convertToFormat(QImage::Format_RGB32)))
        return {};
    if (!png) {
        data = withExif(data, exifSegment(original));
        // A profile Qt could not read (so the picture has none) is still the one its values are in: copied as it is.
        if (!image.colorSpace().isValid())
            data = withIcc(data, iccSegments(original));
    }
    return data;
}

std::vector<Version> versions(const net::DavClient &dav, FileId fileId)
{
    const auto &connection = dav.connection();
    const QUrl url = connection.davUrl(u"versions/"_s + connection.userId + u"/versions/"_s + QString::number(fileId));
    const auto label = dav::prop::nc(u"version-label");
    std::vector<Version> result;
    for (const auto &resource : dav.propfind(url, 1, {dav::prop::lastModified, label})) {
        if (resource.isCollection())
            continue;
        result.push_back({resource.lastPathComponent(), resource.string(label).value_or(QString())});
    }
    return result;
}

bool keepOriginal(const net::DavClient &dav, FileId fileId, double modifiedAt)
{
    auto list = versions(dav, fileId);
    if (list.empty())
        return false;
    for (const auto &version : list) {
        // Applied before: that version stays the original (nothing is relabelled).
        if (version.label.startsWith(originalLabel))
            return true;
    }
    // The current version: its id is the file's modification time; else the newest.
    const QString current = QString::number(qint64(modifiedAt));
    auto it = std::find_if(list.begin(), list.end(), [&](const Version &v) { return v.id == current; });
    if (it == list.end())
        it = std::max_element(list.begin(), list.end(), [](const Version &a, const Version &b) { return a.id.toLongLong() < b.id.toLongLong(); });
    const QString label = it->label.isEmpty() ? originalLabel : originalLabel + u": "_s + it->label;
    const auto &connection = dav.connection();
    const QUrl url = connection.davUrl(u"versions/"_s + connection.userId + u"/versions/"_s + QString::number(fileId) + u'/' + it->id);
    dav.proppatch(url, {{dav::prop::nc(u"version-label"), dav::PropValue{label}}});
    // Read back: a server that does not keep labels must not get the file overwritten.
    for (const auto &version : versions(dav, fileId)) {
        if (version.id == it->id)
            return version.label == label;
    }
    return false;
}

void restoreOriginal(const net::DavClient &dav, FileId fileId)
{
    const auto &connection = dav.connection();
    for (const auto &version : versions(dav, fileId)) {
        if (!version.label.startsWith(originalLabel))
            continue;
        const QUrl from = connection.davUrl(u"versions/"_s + connection.userId + u"/versions/"_s + QString::number(fileId) + u'/' + version.id);
        dav.move(from, connection.davUrl(u"versions/"_s + connection.userId + u"/restore/target"_s), true);
        return;
    }
    throw net::NetworkError(net::NetworkError::Kind::NotFound, QStringLiteral("No original version"), 404);
}

int put(const net::DavClient &dav, const QString &userPath, const QByteArray &data, const QString &etag, const QByteArray &contentType)
{
    net::Request request;
    request.method = "PUT";
    request.url = dav.connection().filesUrl(userPath);
    request.headers = dav.connection().standardHeaders();
    request.header("Content-Type", contentType);
    if (etag.isEmpty())
        request.header("If-None-Match", "*");
    else
        request.header("If-Match", '"' + etag.toUtf8() + '"');
    request.body = data;
    request.timeoutMs = 300'000;
    return dav.send(request).status;
}

} // namespace ncp::edit::files
