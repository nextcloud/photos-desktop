// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosCore/StickerBook.swift, PhotosMedia/StickerMaker.swift.

#include "StickerBook.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {
/// Foundation's `Date` is encoded as seconds since 1 January 2001 (JSONEncoder's default strategy).
constexpr qint64 referenceDate = 978'307'200;
} // namespace

QString Sticker::fileName() const
{
    return id.toString(QUuid::WithoutBraces).toUpper() + u".png"_s;
}

QJsonObject Sticker::toJson() const
{
    QJsonObject json{{u"id"_s, id.toString(QUuid::WithoutBraces).toUpper()},
                     {u"createdAt"_s, double(createdAt.toMSecsSinceEpoch()) / 1000.0 - referenceDate},
                     {u"style"_s, style},
                     {u"width"_s, width},
                     {u"height"_s, height}};
    if (sourceFileId)
        json.insert(u"sourceFileId"_s, double(*sourceFileId));
    if (!pack.isEmpty())
        json.insert(u"pack"_s, pack);
    return json;
}

std::optional<Sticker> Sticker::fromJson(const QJsonObject &json)
{
    Sticker sticker;
    sticker.id = QUuid::fromString(json.value(u"id"_s).toString());
    if (sticker.id.isNull())
        return std::nullopt;
    sticker.createdAt = QDateTime::fromMSecsSinceEpoch(qint64((json.value(u"createdAt"_s).toDouble() + referenceDate) * 1000));
    if (json.contains(u"sourceFileId"_s) && !json.value(u"sourceFileId"_s).isNull())
        sticker.sourceFileId = qint64(json.value(u"sourceFileId"_s).toDouble());
    sticker.pack = json.value(u"pack"_s).toString();
    sticker.style = json.value(u"style"_s).toString(u"outline"_s);
    sticker.width = json.value(u"width"_s).toInt();
    sticker.height = json.value(u"height"_s).toInt();
    return sticker;
}

// MARK: - Cut-out

namespace StickerCutout {

QStringList styles()
{
    return {u"cutout"_s, u"outline"_s, u"shadow"_s, u"comic"_s};
}

std::vector<StickerStroke> strokesFromJson(const QJsonArray &array)
{
    std::vector<StickerStroke> strokes;
    for (const auto &value : array) {
        const auto object = value.toObject();
        StickerStroke stroke;
        const QString kind = object.value(u"kind"_s).toString();
        stroke.kind = kind == u"brush" ? StickerStroke::Kind::Brush
                      : kind == u"erase" ? StickerStroke::Kind::Erase
                                         : StickerStroke::Kind::Lasso;
        stroke.width = object.value(u"width"_s).toDouble(0.04);
        for (const auto &point : object.value(u"points"_s).toArray()) {
            const auto pair = point.toArray();
            if (pair.size() == 2)
                stroke.points.append(QPointF(pair[0].toDouble(), pair[1].toDouble()));
        }
        if (!stroke.points.isEmpty())
            strokes.push_back(stroke);
    }
    return strokes;
}

QImage mask(const QSize &size, const std::vector<StickerStroke> &strokes)
{
    QImage result(size, QImage::Format_Grayscale8);
    result.fill(Qt::black);
    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing);
    const double shortSide = std::min(size.width(), size.height());
    for (const auto &stroke : strokes) {
        QPolygonF points;
        for (const auto &point : stroke.points)
            points.append(QPointF(point.x() * size.width(), point.y() * size.height()));
        const QColor color = stroke.kind == StickerStroke::Kind::Erase ? Qt::black : Qt::white;
        if (stroke.kind == StickerStroke::Kind::Lasso) {
            if (points.size() < 3)
                continue;
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawPolygon(points, Qt::WindingFill);
        } else {
            painter.setPen(QPen(color, std::max(1.0, stroke.width * shortSide), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.setBrush(Qt::NoBrush);
            if (points.size() == 1)
                painter.drawPoint(points.first());
            else
                painter.drawPolyline(points);
        }
    }
    painter.end();
    return result;
}

namespace {

/// The bounding box of the kept part of a mask; empty when nothing is kept.
QRect keptBounds(const QImage &mask)
{
    int left = mask.width(), top = mask.height(), right = -1, bottom = -1;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar *line = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            if (line[x] > 16) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
    }
    return right < 0 ? QRect() : QRect(QPoint(left, top), QPoint(right, bottom));
}

/// A one-colour silhouette of an image with alpha.
QImage silhouette(const QImage &cut, const QColor &color)
{
    QImage result = cut;
    QPainter painter(&result);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(result.rect(), color);
    painter.end();
    return result;
}

/// Draws `shape` around its outline: a cheap dilation by `radius`.
void dilated(QPainter &painter, const QImage &shape, const QPointF &origin, double radius)
{
    if (radius <= 0)
        return;
    const int steps = std::max(12, int(radius * 1.2));
    for (double r : {radius, radius * 0.5}) {
        for (int i = 0; i < steps; ++i) {
            const double angle = 2 * std::numbers::pi * i / steps;
            painter.drawImage(origin + QPointF(r * std::cos(angle), r * std::sin(angle)), shape);
        }
    }
}

} // namespace

QImage make(const QImage &photo, const QImage &maskImage, const QString &style, int maximumSide)
{
    if (photo.isNull() || maskImage.isNull())
        return {};
    const QImage scaledMask = maskImage.size() == photo.size()
                                  ? maskImage.convertToFormat(QImage::Format_Grayscale8)
                                  : maskImage.scaled(photo.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                        .convertToFormat(QImage::Format_Grayscale8);
    const QRect bounds = keptBounds(scaledMask);
    if (bounds.isEmpty())
        return {};
    // The cut-out at the photo's resolution, cropped to what is kept.
    QImage cut = photo.copy(bounds).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    cut.setAlphaChannel(scaledMask.copy(bounds));
    const double scale = std::min(1.0, double(maximumSide) * 0.86 / std::max(cut.width(), cut.height()));
    if (scale < 1)
        cut = cut.scaled(cut.size() * scale, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    const double side = std::max(cut.width(), cut.height());
    const double outline = style == u"cutout" || style == u"shadow" ? 0 : std::max(2.0, side * 0.025);
    const double comic = style == u"comic" ? std::max(2.0, side * 0.012) : 0;
    const double shadow = style == u"cutout" ? 0 : std::max(2.0, side * 0.02);
    const double pad = outline + comic + shadow * 2 + 2;
    QImage result(QSize(int(cut.width() + 2 * pad), int(cut.height() + 2 * pad)), QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QPointF origin(pad, pad);
    // A faint shadow (strong for the Shadow style), then the comic's dark rim, the white border, the picture.
    if (shadow > 0) {
        const QImage dark = silhouette(cut, QColor(0, 0, 0, style == u"shadow" ? 70 : 28));
        dilated(painter, dark, origin + QPointF(0, shadow), outline + comic + shadow * 0.6);
    }
    if (comic > 0)
        dilated(painter, silhouette(cut, QColor(u"#1b1b1b"_s)), origin, outline + comic);
    if (outline > 0)
        dilated(painter, silhouette(cut, Qt::white), origin, outline);
    painter.drawImage(origin, cut);
    painter.end();
    if (std::max(result.width(), result.height()) > maximumSide)
        result = result.scaled(maximumSide, maximumSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return result;
}

} // namespace StickerCutout

// MARK: - System segmentation

namespace StickerSegmenter {

bool isAvailable()
{
#ifdef Q_OS_WIN
    // Windows AI (SPEC-2026-11-27 §9): the Windows App SDK's ImageObjectExtractor (Microsoft.Windows.AI.Imaging) on
    // Copilot+ PCs. The SDK is not part of this build; a build with it defines NCP_HAVE_WINDOWS_APP_SDK and asks
    // ImageObjectExtractor::GetReadyState() here.
#ifdef NCP_HAVE_WINDOWS_APP_SDK
#error "Windows AI segmentation is not implemented yet"
#endif
#endif
    return false;
}

QImage segment(const QImage &picture)
{
    Q_UNUSED(picture)
    return {}; // Never reached while isAvailable() is false.
}

QString unavailableReason()
{
#ifdef Q_OS_WIN
    return QCoreApplication::translate("StickerBook", "Automatic cut-outs need Windows AI, which is not available on this PC. "
                                                      "Draw around the subject instead.");
#else
    return QCoreApplication::translate("StickerBook", "Draw around the subject to cut it out.");
#endif
}

} // namespace StickerSegmenter

// MARK: - Book

StickerBook::StickerBook(QString directory)
    : m_directory(std::move(directory))
{
}

QString StickerBook::listFile() const
{
    return QDir(m_directory).filePath(u"stickers.json"_s);
}

QString StickerBook::path(const Sticker &sticker) const
{
    return QDir(m_directory).filePath(sticker.fileName());
}

QList<Sticker> StickerBook::load()
{
    QFile file(listFile());
    QList<Sticker> result;
    if (!file.open(QIODevice::ReadOnly))
        return result;
    const auto array = QJsonDocument::fromJson(file.readAll()).array();
    for (const auto &value : array) {
        if (auto sticker = Sticker::fromJson(value.toObject()); sticker && QFileInfo::exists(path(*sticker)))
            result.append(*sticker);
    }
    return result;
}

bool StickerBook::save(const QList<Sticker> &stickers)
{
    QJsonArray array;
    for (const auto &sticker : stickers)
        array.append(sticker.toJson());
    QSaveFile file(listFile());
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(array).toJson(QJsonDocument::Compact));
    return file.commit();
}

std::optional<Sticker> StickerBook::add(const QImage &image, std::optional<qint64> source, const QString &pack, const QString &style)
{
    if (image.isNull() || !QDir().mkpath(m_directory))
        return std::nullopt;
    Sticker sticker;
    sticker.id = QUuid::createUuid();
    sticker.createdAt = QDateTime::currentDateTimeUtc();
    sticker.sourceFileId = source;
    sticker.pack = pack;
    sticker.style = style;
    sticker.width = image.width();
    sticker.height = image.height();
    if (!image.save(path(sticker), "PNG"))
        return std::nullopt;
    auto stickers = load();
    stickers.prepend(sticker);
    if (!save(stickers))
        return std::nullopt;
    return sticker;
}

void StickerBook::remove(const QList<QUuid> &ids)
{
    auto stickers = load();
    const QSet<QUuid> wanted(ids.begin(), ids.end());
    for (const auto &sticker : std::as_const(stickers)) {
        if (wanted.contains(sticker.id))
            QFile::remove(path(sticker));
    }
    stickers.removeIf([&](const Sticker &sticker) { return wanted.contains(sticker.id); });
    save(stickers);
}

int StickerBook::importPaths(const QStringList &paths)
{
    if (!QDir().mkpath(m_directory))
        return 0;
    auto stickers = load();
    QSet<QUuid> known;
    for (const auto &sticker : std::as_const(stickers))
        known.insert(sticker.id);
    QList<Sticker> added;
    auto importImage = [&](const QString &file, std::optional<Sticker> entry) {
        QImage image(file);
        if (image.isNull())
            return;
        Sticker sticker = entry.value_or(Sticker{});
        if (sticker.id.isNull())
            sticker.id = QUuid::createUuid();
        if (known.contains(sticker.id))
            return;
        if (!sticker.createdAt.isValid())
            sticker.createdAt = QFileInfo(file).lastModified().toUTC();
        if (sticker.style.isEmpty())
            sticker.style = u"cutout"_s;
        sticker.width = image.width();
        sticker.height = image.height();
        const QString target = path(sticker);
        // A real PNG is kept byte for byte; anything else (a JPEG, or a JPEG named .png) is stored as a PNG.
        const bool png = QImageReader::imageFormat(file) == "png";
        if (!(png ? QFile::copy(file, target) : image.save(target, "PNG")))
            return;
        known.insert(sticker.id);
        added.append(sticker);
    };
    for (const auto &entry : paths) {
        const QFileInfo info(entry);
        if (info.isDir()) {
            // A sticker book of the Apple app: its list keeps ids, packs and dates.
            const QDir dir(entry);
            QFile list(dir.filePath(u"stickers.json"_s));
            QSet<QString> listed;
            if (list.open(QIODevice::ReadOnly)) {
                for (const auto &value : QJsonDocument::fromJson(list.readAll()).array()) {
                    if (auto sticker = Sticker::fromJson(value.toObject())) {
                        listed.insert(sticker->fileName());
                        importImage(dir.filePath(sticker->fileName()), sticker);
                    }
                }
            }
            for (const auto &name : dir.entryList({u"*.png"_s, u"*.PNG"_s}, QDir::Files)) {
                if (!listed.contains(name))
                    importImage(dir.filePath(name), std::nullopt);
            }
        } else if (info.isFile()) {
            importImage(entry, std::nullopt);
        }
    }
    if (added.isEmpty())
        return 0;
    std::sort(added.begin(), added.end(), [](const Sticker &a, const Sticker &b) { return a.createdAt > b.createdAt; });
    save(added + stickers);
    return int(added.size());
}

QStringList StickerBook::packs()
{
    QStringList result;
    for (const auto &sticker : load()) {
        if (!sticker.pack.isEmpty() && !result.contains(sticker.pack))
            result.append(sticker.pack);
    }
    return result;
}

} // namespace ncp::core
