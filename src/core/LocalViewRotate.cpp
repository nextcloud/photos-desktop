// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalViewRotate.h"

#include "LocalFiles.h"
#include "media/Decoders.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTransform>

#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;

namespace ncp::core::LocalViewRotate {

namespace {

constexpr qint64 maxHeaderBytes = 2 * 1024 * 1024;

quint32 readUnsigned(const QByteArray &data, qint64 at, int bytes, bool bigEndian)
{
    quint32 value = 0;
    for (int i = 0; i < bytes; ++i) {
        const quint32 byte = quint8(data.at(at + (bigEndian ? i : bytes - 1 - i)));
        value = (value << 8) | byte;
    }
    return value;
}

void writeUnsigned(QByteArray &data, qint64 at, int bytes, quint32 value, bool bigEndian)
{
    for (int i = 0; i < bytes; ++i) {
        const int shift = 8 * (bigEndian ? bytes - 1 - i : i);
        data[at + i] = char((value >> shift) & 0xff);
    }
}

QByteArray shortBytes(int value, bool bigEndian)
{
    QByteArray bytes(2, '\0');
    writeUnsigned(bytes, 0, 2, quint32(value), bigEndian);
    return bytes;
}

void parseExif(const QByteArray &header, qint64 segment, qint64 segmentLength, JpegInfo &info)
{
    info.hasExif = true;
    info.exifSegment = segment;
    info.exifSegmentLength = segmentLength;
    const qint64 tiff = segment + 4 + 6;
    const qint64 tiffLength = segment + segmentLength - tiff;
    info.tiffStart = tiff;
    if (tiffLength < 8) {
        info.understood = false;
        return;
    }
    const QByteArray order = header.mid(tiff, 2);
    if (order != "II" && order != "MM") {
        info.understood = false;
        return;
    }
    const bool big = order == "MM";
    info.bigEndian = big;
    if (readUnsigned(header, tiff + 2, 2, big) != 42) {
        info.understood = false;
        return;
    }
    const quint32 ifd0 = readUnsigned(header, tiff + 4, 4, big);
    if (ifd0 < 8 || qint64(ifd0) + 2 > tiffLength) {
        info.understood = false;
        return;
    }
    const int count = int(readUnsigned(header, tiff + ifd0, 2, big));
    if (qint64(ifd0) + 2 + qint64(count) * 12 + 4 > tiffLength) {
        info.understood = false;
        return;
    }
    info.ifd0 = ifd0;
    info.ifd0Count = count;
    for (int i = 0; i < count; ++i) {
        const qint64 entry = tiff + ifd0 + 2 + qint64(i) * 12;
        if (readUnsigned(header, entry, 2, big) != 0x0112)
            continue;
        if (readUnsigned(header, entry + 2, 2, big) != 3 || readUnsigned(header, entry + 4, 4, big) != 1) {
            info.understood = false; // an orientation that is not one SHORT: leave the file alone
            return;
        }
        info.orientationOffset = entry + 8;
        const int value = int(readUnsigned(header, entry + 8, 2, big));
        info.orientation = value >= 1 && value <= 8 ? value : 1;
    }
}

void findXmpOrientation(const QByteArray &header, qint64 dataStart, qint64 dataLength, JpegInfo &info)
{
    static const QRegularExpression attribute(uR"(tiff:Orientation\s*=\s*["']([1-8])["'])"_s);
    static const QRegularExpression element(uR"(<tiff:Orientation>\s*([1-8])\s*</tiff:Orientation>)"_s);
    const QString text = QString::fromLatin1(header.mid(dataStart, dataLength));
    for (const auto *pattern : {&attribute, &element}) {
        const auto match = pattern->match(text);
        if (match.hasMatch()) {
            info.xmpDigitOffset = dataStart + match.capturedStart(1);
            return;
        }
    }
}

/// A minimal Exif APP1 segment with only the orientation (big-endian TIFF).
QByteArray minimalExifSegment(int orientation)
{
    QByteArray tiff("MM\0*\0\0\0\x08", 8);
    QByteArray ifd(2 + 12 + 4, '\0');
    writeUnsigned(ifd, 0, 2, 1, true);
    writeUnsigned(ifd, 2, 2, 0x0112, true);
    writeUnsigned(ifd, 4, 2, 3, true);
    writeUnsigned(ifd, 6, 4, 1, true);
    writeUnsigned(ifd, 10, 2, quint32(orientation), true);
    tiff += ifd;
    QByteArray segment("\xff\xe1\0\0Exif\0\0", 10);
    segment += tiff;
    writeUnsigned(segment, 2, 2, quint32(segment.size() - 2), true);
    return segment;
}

/// The Exif segment with IFD0 copied to its end and the orientation added (sorted by tag); empty when too large.
QByteArray exifWithOrientation(const QByteArray &header, const JpegInfo &info, int orientation)
{
    const bool big = info.bigEndian;
    QByteArray tiff = header.mid(info.tiffStart, info.exifSegment + info.exifSegmentLength - info.tiffStart);
    const qint64 oldIfd = info.ifd0;
    QList<QByteArray> entries;
    for (int i = 0; i < info.ifd0Count; ++i)
        entries.append(tiff.mid(oldIfd + 2 + qint64(i) * 12, 12));
    QByteArray added(12, '\0');
    writeUnsigned(added, 0, 2, 0x0112, big);
    writeUnsigned(added, 2, 2, 3, big);
    writeUnsigned(added, 4, 4, 1, big);
    writeUnsigned(added, 8, 2, quint32(orientation), big);
    const auto position = std::find_if(entries.begin(), entries.end(), [&](const QByteArray &entry) {
        return readUnsigned(entry, 0, 2, big) > 0x0112;
    });
    entries.insert(position, added);
    const QByteArray next = tiff.mid(oldIfd + 2 + qint64(info.ifd0Count) * 12, 4);
    if (tiff.size() % 2)
        tiff.append('\0');
    const qint64 newIfd = tiff.size();
    QByteArray count(2, '\0');
    writeUnsigned(count, 0, 2, quint32(entries.size()), big);
    tiff += count;
    for (const auto &entry : entries)
        tiff += entry;
    tiff += next;
    writeUnsigned(tiff, 4, 4, quint32(newIfd), big);
    if (2 + 6 + tiff.size() > 0xffff)
        return {};
    QByteArray segment("\xff\xe1\0\0Exif\0\0", 10);
    segment += tiff;
    writeUnsigned(segment, 2, 2, quint32(segment.size() - 2), true);
    return segment;
}

} // namespace

int rotated(int orientation, bool clockwise)
{
    // Turning what is shown clockwise: 1→6→3→8→1 (upright), 2→7→4→5→2 (mirrored); the other way round backwards.
    static constexpr std::array<int, 9> cw{0, 6, 7, 8, 5, 2, 3, 4, 1};
    static constexpr std::array<int, 9> ccw{0, 8, 5, 6, 7, 4, 1, 2, 3};
    if (orientation < 1 || orientation > 8)
        orientation = 1;
    return clockwise ? cw[size_t(orientation)] : ccw[size_t(orientation)];
}

int orientationForTurns(int quarterTurns)
{
    int orientation = 1;
    for (int i = 0; i < ((quarterTurns % 4) + 4) % 4; ++i)
        orientation = rotated(orientation, true);
    return orientation;
}

JpegInfo readJpeg(const QByteArray &header)
{
    JpegInfo info;
    if (header.size() < 4 || quint8(header.at(0)) != 0xff || quint8(header.at(1)) != 0xd8)
        return info;
    info.isJpeg = true;
    info.understood = true;
    qint64 pos = 2;
    bool first = true;
    while (pos + 4 <= header.size()) {
        if (quint8(header.at(pos)) != 0xff) {
            info.understood = false;
            return info;
        }
        const quint8 marker = quint8(header.at(pos + 1));
        if (marker == 0xff) {
            ++pos;
            continue;
        }
        if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd8)) {
            pos += 2;
            continue;
        }
        if (marker == 0xda || marker == 0xd9) {
            info.headerLength = pos;
            return info;
        }
        const qint64 length = readUnsigned(header, pos + 2, 2, true);
        if (length < 2 || pos + 2 + length > header.size()) {
            info.understood = false;
            return info;
        }
        const qint64 data = pos + 4;
        const qint64 dataLength = length - 2;
        if (first && marker == 0xe0)
            info.insertAt = pos + 2 + length;
        first = false;
        if (marker == 0xe1) {
            if (!info.hasExif && dataLength >= 6 && header.mid(data, 6) == QByteArray("Exif\0\0", 6)) {
                parseExif(header, pos, 2 + length, info);
                if (!info.understood)
                    return info;
            } else if (header.mid(data, 29) == QByteArray("http://ns.adobe.com/xap/1.0/\0", 29)) {
                findXmpOrientation(header, data, dataLength, info);
            }
        }
        pos += 2 + length;
    }
    // No scan in what was read: not a header this code can rewrite.
    info.understood = false;
    return info;
}

Plan planJpeg(const QByteArray &header, bool clockwise)
{
    Plan plan;
    const JpegInfo info = readJpeg(header);
    if (!info.isJpeg || !info.understood)
        return plan;
    plan.orientation = rotated(info.orientation, clockwise);
    QByteArray withXmp = header.left(info.headerLength);
    if (info.xmpDigitOffset >= 0)
        withXmp[info.xmpDigitOffset] = char('0' + plan.orientation);
    if (info.orientationOffset >= 0) {
        plan.patches.append({info.orientationOffset, shortBytes(plan.orientation, info.bigEndian)});
        if (info.xmpDigitOffset >= 0)
            plan.patches.append({info.xmpDigitOffset, QByteArray(1, char('0' + plan.orientation))});
        plan.ok = true;
        return plan;
    }
    if (info.hasExif) {
        const QByteArray segment = exifWithOrientation(withXmp, info, plan.orientation);
        if (segment.isEmpty())
            return plan;
        plan.newHeader = withXmp.left(info.exifSegment) + segment + withXmp.mid(info.exifSegment + info.exifSegmentLength);
    } else {
        plan.newHeader = withXmp.left(info.insertAt) + minimalExifSegment(plan.orientation) + withXmp.mid(info.insertAt);
    }
    plan.replaceLength = info.headerLength;
    plan.ok = true;
    return plan;
}

QByteArray applied(const QByteArray &header, const Plan &plan)
{
    if (!plan.ok)
        return header;
    if (!plan.patches.isEmpty()) {
        QByteArray result = header;
        for (const auto &patch : plan.patches)
            result.replace(patch.offset, patch.bytes.size(), patch.bytes);
        return result;
    }
    return plan.newHeader + header.mid(plan.replaceLength);
}

bool canRotateInPlace(const QString &path)
{
    const QFileInfo info(path);
    const QString suffix = info.suffix().toLower();
    if ((suffix != u"jpg" && suffix != u"jpeg" && suffix != u"jpe") || !info.isWritable())
        return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    return planJpeg(file.read(maxHeaderBytes), true).ok;
}

bool rotateInPlace(const QString &path, bool clockwise, QString *error)
{
    const auto fail = [error](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        return fail(source.errorString());
    const QByteArray header = source.read(maxHeaderBytes);
    source.close();
    const Plan plan = planJpeg(header, clockwise);
    if (!plan.ok)
        return fail(u"The orientation of this file cannot be changed."_s);
    if (!plan.patches.isEmpty()) {
        // Two bytes (and an XMP digit) in place: nothing else of the file is touched.
        QFile file(path);
        if (!file.open(QIODevice::ReadWrite))
            return fail(file.errorString());
        for (const auto &patch : plan.patches) {
            if (!file.seek(patch.offset) || file.write(patch.bytes) != patch.bytes.size())
                return fail(file.errorString());
        }
        if (!file.flush())
            return fail(file.errorString());
    } else {
        QSaveFile out(path);
        out.setDirectWriteFallback(false);
        if (!out.open(QIODevice::WriteOnly))
            return fail(out.errorString());
        out.write(plan.newHeader);
        QFile rest(path);
        if (!rest.open(QIODevice::ReadOnly) || !rest.seek(plan.replaceLength))
            return fail(rest.errorString());
        while (!rest.atEnd()) {
            const QByteArray chunk = rest.read(1024 * 1024);
            if (chunk.isEmpty() || out.write(chunk) != chunk.size())
                return fail(out.errorString());
        }
        rest.close();
        if (!out.commit())
            return fail(out.errorString());
    }
    // Read back what was written.
    QFile check(path);
    if (!check.open(QIODevice::ReadOnly))
        return fail(check.errorString());
    const JpegInfo after = readJpeg(check.read(maxHeaderBytes));
    if (!after.understood || after.orientation != plan.orientation)
        return fail(u"The file did not take the new orientation."_s);
    return true;
}

QImage turned(const QImage &image, int quarterTurns)
{
    const int turns = ((quarterTurns % 4) + 4) % 4;
    if (turns == 0 || image.isNull())
        return image;
    return image.transformed(QTransform().rotate(90.0 * turns));
}

bool saveRotatedCopy(const QString &source, const QString &target, int quarterTurns, QString *error)
{
    const auto fail = [error](const QString &text) {
        if (error)
            *error = text;
        return false;
    };
    const QImage image = media::decodeFile(source, 0);
    if (image.isNull())
        return fail(u"The picture could not be read."_s);
    const QString suffix = QFileInfo(target).suffix().toLower();
    QByteArray format = "jpeg";
    if (suffix == u"png" || suffix == u"webp" || suffix == u"tif" || suffix == u"tiff")
        format = suffix == u"tif" ? QByteArray("tiff") : suffix.toLatin1();
    QSaveFile out(target);
    if (!out.open(QIODevice::WriteOnly))
        return fail(out.errorString());
    QImageWriter writer(&out, format);
    if (format == "jpeg")
        writer.setQuality(95);
    const QImage result = turned(image, quarterTurns);
    if (!writer.write(format == "jpeg" ? result.convertToFormat(QImage::Format_RGB32) : result))
        return fail(writer.errorString());
    if (!out.commit())
        return fail(out.errorString());
    // The copy sorts where the original does.
    const auto captured = LocalFiles::captureTime(source);
    QFile copy(target);
    if (copy.open(QIODevice::ReadWrite))
        copy.setFileTime(captured ? *captured : QFileInfo(source).lastModified(), QFileDevice::FileModificationTime);
    return true;
}

} // namespace ncp::core::LocalViewRotate
