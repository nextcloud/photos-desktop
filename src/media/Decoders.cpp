// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Decoders.h"
#include "domain/TileDecode.h"

#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QtMath>

#include <cmath>
#include <memory>

#ifdef NCP_HAVE_LIBHEIF
#include <libheif/heif.h>
#endif
#ifdef NCP_HAVE_LIBRAW
#include <libraw/libraw.h>
#endif

namespace ncp::media {

static QImage scaledToFit(QImage image, int maxPixels)
{
    if (image.isNull() || maxPixels <= 0)
        return image;
    if (std::max(image.width(), image.height()) <= maxPixels)
        return image;
    return image.scaled(maxPixels, maxPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

bool isHeif(const QString &mimeType, const QString &name)
{
    if (mimeType == u"image/heic" || mimeType == u"image/heif" || mimeType == u"image/avif" ||
        mimeType == u"image/heic-sequence" || mimeType == u"image/heif-sequence")
        return true;
    const auto suffix = QFileInfo(name).suffix().toLower();
    return suffix == u"heic" || suffix == u"heif" || suffix == u"avif" || suffix == u"hif";
}

[[maybe_unused]] static bool isRaw(const QString &mimeType, const QString &name)
{
    if (mimeType == u"image/x-dcraw" || mimeType == u"image/x-adobe-dng")
        return true;
    static const QStringList raw{QStringLiteral("dng"), QStringLiteral("cr2"), QStringLiteral("cr3"),
                                 QStringLiteral("nef"), QStringLiteral("arw"), QStringLiteral("raf"),
                                 QStringLiteral("orf"), QStringLiteral("rw2"), QStringLiteral("pef"),
                                 QStringLiteral("srw")};
    return raw.contains(QFileInfo(name).suffix().toLower());
}

// memory-perf: a decode for a tile (see domain::TileDecode).
QSize TileTarget::sizeFor(const QSize &source, int maxPixels) const
{
    if (box.width() > 0 && box.height() > 0)
        return domain::TileDecode::decodedSizeCovering(source, box, maxPixels);
    return domain::TileDecode::decodedSize(source, side, fill, maxPixels);
}

QImage scaleForTile(QImage image, int maxPixels, const TileTarget &target)
{
    if (image.isNull() || !target.isSet())
        return image;
    const QSize size = target.sizeFor(image.size(), maxPixels);
    if (size == image.size())
        return image;
    return image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

QImage scaleForTile(QImage image, int maxPixels, int side, bool fill)
{
    return scaleForTile(std::move(image), maxPixels, TileTarget{side, fill, {}});
}

static QImage decodeWithQt(QIODevice *device, int maxPixels, const TileTarget &tile = {})
{
    QImageReader reader(device);
    reader.setAutoTransform(true);
    QSize size = reader.size();
    // The reader's size is before the EXIF orientation; a quarter turn swaps the sides.
    const bool turned = reader.transformation() & QImageIOHandler::TransformationRotate90;
    if (size.isValid() && turned)
        size.transpose();
    QSize target;
    if (tile.isSet() && size.isValid())
        target = tile.sizeFor(size, maxPixels);
    else if (maxPixels > 0 && size.isValid() && std::max(size.width(), size.height()) > maxPixels)
        target = size.scaled(maxPixels, maxPixels, Qt::KeepAspectRatio);
    if (target.isValid() && target != size) {
        // Decode at a reduced size where the format supports it (JPEG decodes at 1/2, 1/4, 1/8 for free).
        if (turned)
            target.transpose();
        reader.setScaledSize(target);
    }
    QImage image = reader.read();
    return scaleForTile(scaledToFit(std::move(image), maxPixels), maxPixels, tile);
}

bool fitsAllocationLimit(QSize size, int bytesPerPixel)
{
    if (size.width() <= 0 || size.height() <= 0)
        return false;
    const qint64 limitMb = QImageReader::allocationLimit();
    if (limitMb <= 0)
        return true;
    return qint64(size.width()) * qint64(size.height()) * bytesPerPixel <= limitMb * 1024 * 1024;
}

#ifdef NCP_HAVE_LIBHEIF
namespace {
/// The colour space of an nclx box (ITU-T H.273 code points), from the primaries libheif decoded.
QColorSpace colorSpaceFromNclx(const heif_color_profile_nclx &nclx)
{
    // Unspecified primaries: nothing to say (the picture is taken as sRGB, as everywhere else).
    if (nclx.color_primaries == heif_color_primaries_unspecified)
        return {};
    QColorSpace::TransferFunction transfer = QColorSpace::TransferFunction::SRgb;
    float gamma = 0;
    switch (int(nclx.transfer_characteristics)) {
    case 8:
        transfer = QColorSpace::TransferFunction::Linear;
        break;
    case 4:
        transfer = QColorSpace::TransferFunction::Gamma;
        gamma = 2.2f;
        break;
    case 5:
        transfer = QColorSpace::TransferFunction::Gamma;
        gamma = 2.8f;
        break;
    default:
        break; // sRGB (13), and the BT.709-like curves phone pictures use
    }
    // The primaries Qt names (so that the profile written later is the standard one), else as libheif decoded them.
    switch (int(nclx.color_primaries)) {
    case 1:
        return QColorSpace(QColorSpace::Primaries::SRgb, transfer, gamma);
    case 9:
        return QColorSpace(QColorSpace::Primaries::Bt2020, transfer, gamma);
    case 12:
        return QColorSpace(QColorSpace::Primaries::DciP3D65, transfer, gamma);
    default:
        break;
    }
    const QColorSpace space(QPointF(nclx.color_primary_white_x, nclx.color_primary_white_y),
                            QPointF(nclx.color_primary_red_x, nclx.color_primary_red_y),
                            QPointF(nclx.color_primary_green_x, nclx.color_primary_green_y),
                            QPointF(nclx.color_primary_blue_x, nclx.color_primary_blue_y), transfer, gamma);
    return space.isValid() ? space : QColorSpace();
}

/// The picture's colour profile: the embedded ICC profile, else the nclx colour description (most iPhone HEICs are
/// Display P3). Without it the pixels would be read, edited and written as sRGB.
QColorSpace heifColorSpace(const heif_image_handle *handle)
{
    const auto type = heif_image_handle_get_color_profile_type(handle);
    if (type == heif_color_profile_type_prof || type == heif_color_profile_type_rICC) {
        const size_t size = heif_image_handle_get_raw_color_profile_size(handle);
        if (size > 0 && size < 4 * 1024 * 1024) {
            QByteArray icc(qsizetype(size), Qt::Uninitialized);
            if (heif_image_handle_get_raw_color_profile(handle, icc.data()).code == heif_error_Ok) {
                const QColorSpace space = QColorSpace::fromIccProfile(icc);
                if (space.isValid() && space.colorModel() == QColorSpace::ColorModel::Rgb)
                    return space;
            }
        }
    }
    heif_color_profile_nclx *nclx = nullptr;
    QColorSpace space;
    if (heif_image_handle_get_nclx_color_profile(handle, &nclx).code == heif_error_Ok && nclx)
        space = colorSpaceFromNclx(*nclx);
    if (nclx)
        heif_nclx_color_profile_free(nclx);
    return space;
}
} // namespace

static QImage decodeHeif(heif_context *context, int maxPixels)
{
    heif_image_handle *handle = nullptr;
    if (heif_context_get_primary_image_handle(context, &handle).code != heif_error_Ok)
        return {};
    // A small request can use an embedded thumbnail (iPhone HEICs carry a 320 px one).
    heif_image_handle *source = handle;
    heif_image_handle *thumbnail = nullptr;
    if (maxPixels > 0 && maxPixels <= 320 && heif_image_handle_get_number_of_thumbnails(handle) > 0) {
        heif_item_id id = 0;
        heif_image_handle_get_list_of_thumbnail_IDs(handle, &id, 1);
        if (heif_image_handle_get_thumbnail(handle, id, &thumbnail).code == heif_error_Ok)
            source = thumbnail;
    }
    // libheif always decodes at full size (there is no scaled decode, only the thumbnail above): a picture larger
    // than Qt's image readers would allocate is not decoded at all (a few bytes of HEIF can claim gigapixels).
    const QSize claimed(heif_image_handle_get_width(source), heif_image_handle_get_height(source));
    QImage result;
    if (fitsAllocationLimit(claimed, 4)) {
        heif_image *image = nullptr;
        const auto error =
            heif_decode_image(source, &image, heif_colorspace_RGB, heif_chroma_interleaved_RGBA, nullptr);
        if (error.code == heif_error_Ok && image) {
            int stride = 0;
            const uint8_t *data = heif_image_get_plane_readonly(image, heif_channel_interleaved, &stride);
            const int width = heif_image_get_width(image, heif_channel_interleaved);
            const int height = heif_image_get_height(image, heif_channel_interleaved);
            if (data && width > 0 && height > 0)
                result = QImage(data, width, height, stride, QImage::Format_RGBA8888).copy();
            heif_image_release(image);
        }
        if (!result.isNull())
            result.setColorSpace(heifColorSpace(handle));
    }
    if (thumbnail)
        heif_image_handle_release(thumbnail);
    heif_image_handle_release(handle);
    return scaledToFit(std::move(result), maxPixels);
}

/// A context with libheif's own limits as tight as ours (libheif 1.19 and later), so that parsing and decoding
/// allocate no more than Qt's image readers would either.
static heif_context *allocHeifContext()
{
#if LIBHEIF_NUMERIC_VERSION >= ((1 << 24) | (13 << 16))
    // Loads the codec plugins: distributions (Ubuntu 24.04, Fedora, Debian 13) ship libheif's HEVC decoder as a plugin,
    // which without heif_init() is never found and no HEIC decodes. Once per process, never undone: heif_deinit()
    // must not run after exit(), and decoding may happen until then.
    [[maybe_unused]] static const bool initialised = heif_init(nullptr).code == heif_error_Ok;
#endif
    heif_context *context = heif_context_alloc();
#if LIBHEIF_NUMERIC_VERSION >= ((1 << 24) | (19 << 16))
    if (heif_security_limits *limits = heif_context_get_security_limits(context)) {
        const qint64 limitMb = QImageReader::allocationLimit();
        if (limitMb > 0) {
            const uint64_t bytes = uint64_t(limitMb) * 1024 * 1024;
            if (limits->max_image_size_pixels == 0 || limits->max_image_size_pixels > bytes / 4)
                limits->max_image_size_pixels = bytes / 4;
            if (limits->max_memory_block_size == 0 || limits->max_memory_block_size > bytes)
                limits->max_memory_block_size = bytes;
        }
    }
#endif
    return context;
}
#endif

#ifdef NCP_HAVE_LIBRAW
static QImage processedToImage(libraw_processed_image_t *processed)
{
    if (!processed)
        return {};
    QImage image;
    if (processed->type == LIBRAW_IMAGE_JPEG) {
        image.loadFromData(processed->data, int(processed->data_size), "JPEG");
    } else if (processed->type == LIBRAW_IMAGE_BITMAP && processed->colors == 3 && processed->bits == 8) {
        image = QImage(processed->data, processed->width, processed->height, processed->width * 3, QImage::Format_RGB888)
                    .copy();
    }
    LibRaw::dcraw_clear_mem(processed);
    return image;
}

static QImage applyRawFlip(QImage image, int flip)
{
    QTransform transform;
    switch (flip) {
    case 3:
        transform.rotate(180);
        break;
    case 5:
        transform.rotate(-90);
        break;
    case 6:
        transform.rotate(90);
        break;
    default:
        return image;
    }
    return image.transformed(transform);
}

static QImage decodeRaw(LibRaw &raw, int maxPixels)
{
    // The embedded preview is enough for anything but a full-size view.
    if (maxPixels > 0 && raw.unpack_thumb() == LIBRAW_SUCCESS) {
        int error = 0;
        QImage thumb = processedToImage(raw.dcraw_make_mem_thumb(&error));
        if (!thumb.isNull() && std::max(thumb.width(), thumb.height()) >= std::min(maxPixels, 1024))
            return scaledToFit(applyRawFlip(std::move(thumb), raw.imgdata.sizes.flip), maxPixels);
    }
    raw.imgdata.params.use_camera_wb = 1;
    raw.imgdata.params.output_bps = 8;
    raw.imgdata.params.half_size = maxPixels > 0 && maxPixels <= 2048 ? 1 : 0;
    if (raw.unpack() != LIBRAW_SUCCESS || raw.dcraw_process() != LIBRAW_SUCCESS)
        return {};
    int error = 0;
    return scaledToFit(processedToImage(raw.dcraw_make_mem_image(&error)), maxPixels);
}
#endif

QImage decodeFile(const QString &path, int maxPixels, const QString &mimeType)
{
    return decodeFileForTile(path, maxPixels, TileTarget{}, mimeType);
}

QImage decodeFileForTile(const QString &path, int maxPixels, int side, bool fill, const QString &mimeType)
{
    return decodeFileForTile(path, maxPixels, TileTarget{side, fill, {}}, mimeType);
}

QImage decodeFileForTile(const QString &path, int maxPixels, const TileTarget &tile, const QString &mimeType)
{
    Q_UNUSED(mimeType) // only the HEIF and RAW decoders look at it
#ifdef NCP_HAVE_LIBHEIF
    if (isHeif(mimeType, path)) {
        heif_context *context = allocHeifContext();
        QImage image;
        if (heif_context_read_from_file(context, QFile::encodeName(path).constData(), nullptr).code == heif_error_Ok)
            image = decodeHeif(context, maxPixels);
        heif_context_free(context);
        if (!image.isNull())
            return scaleForTile(std::move(image), maxPixels, tile);
    }
#endif
#ifdef NCP_HAVE_LIBRAW
    if (isRaw(mimeType, path)) {
        // LibRaw is several hundred KB: never on a thread's stack.
        auto raw = std::make_unique<LibRaw>();
        if (raw->open_file(QFile::encodeName(path).constData()) == LIBRAW_SUCCESS) {
            QImage image = decodeRaw(*raw, maxPixels);
            if (!image.isNull())
                return scaleForTile(std::move(image), maxPixels, tile);
        }
    }
#endif
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return decodeWithQt(&file, maxPixels, tile);
}

QImage decodeData(const QByteArray &data, int maxPixels, const QString &mimeType)
{
    Q_UNUSED(mimeType) // only the HEIF and RAW decoders look at it
#ifdef NCP_HAVE_LIBHEIF
    if (isHeif(mimeType) || (data.size() > 12 && data.mid(4, 4) == "ftyp" &&
                             (data.mid(8, 4) == "heic" || data.mid(8, 4) == "mif1" || data.mid(8, 4) == "avif"))) {
        heif_context *context = allocHeifContext();
        QImage image;
        if (heif_context_read_from_memory_without_copy(context, data.constData(), size_t(data.size()), nullptr).code ==
            heif_error_Ok)
            image = decodeHeif(context, maxPixels);
        heif_context_free(context);
        if (!image.isNull())
            return image;
    }
#endif
#ifdef NCP_HAVE_LIBRAW
    if (isRaw(mimeType, {})) {
        auto raw = std::make_unique<LibRaw>();
        // const_cast: LibRaw 0.20 (Ubuntu 22.04) takes void *, 0.21 const void *.
        if (raw->open_buffer(const_cast<char *>(data.constData()), size_t(data.size())) == LIBRAW_SUCCESS) {
            QImage image = decodeRaw(*raw, maxPixels);
            if (!image.isNull())
                return image;
        }
    }
#endif
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    return decodeWithQt(&buffer, maxPixels);
}

QSize imageSize(const QString &path)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    return reader.size();
}

// MARK: - BlurHash

static int decode83(QStringView text)
{
    static const QString chars =
        QStringLiteral("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz#$%*+,-.:;=?@[]^_{|}~");
    int value = 0;
    for (const QChar c : text) {
        const auto index = chars.indexOf(c);
        if (index < 0)
            return -1;
        value = value * 83 + int(index);
    }
    return value;
}

static double srgbToLinear(int value)
{
    const double v = value / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

static int linearToSrgb(double value)
{
    const double v = std::clamp(value, 0.0, 1.0);
    return v <= 0.0031308 ? int(v * 12.92 * 255 + 0.5) : int((1.055 * std::pow(v, 1 / 2.4) - 0.055) * 255 + 0.5);
}

static double signPow(double value, double exp)
{
    return std::copysign(std::pow(std::abs(value), exp), value);
}

QImage decodeBlurHash(const QString &hash, int width, int height, double punch)
{
    if (hash.size() < 6)
        return {};
    const int sizeFlag = decode83(QStringView(hash).mid(0, 1));
    if (sizeFlag < 0)
        return {};
    const int numY = sizeFlag / 9 + 1;
    const int numX = sizeFlag % 9 + 1;
    if (hash.size() != 4 + 2 * numX * numY)
        return {};
    const int quantMax = decode83(QStringView(hash).mid(1, 1));
    const double maximum = (quantMax + 1) / 166.0 * punch;
    std::vector<std::array<double, 3>> colors(size_t(numX * numY));
    const int dc = decode83(QStringView(hash).mid(2, 4));
    colors[0] = {srgbToLinear(dc >> 16), srgbToLinear((dc >> 8) & 255), srgbToLinear(dc & 255)};
    for (int i = 1; i < numX * numY; ++i) {
        const int value = decode83(QStringView(hash).mid(4 + i * 2, 2));
        const int r = value / (19 * 19), g = (value / 19) % 19, b = value % 19;
        colors[size_t(i)] = {signPow((r - 9) / 9.0, 2) * maximum, signPow((g - 9) / 9.0, 2) * maximum,
                             signPow((b - 9) / 9.0, 2) * maximum};
    }
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            double r = 0, g = 0, b = 0;
            for (int j = 0; j < numY; ++j) {
                const double basisY = std::cos(M_PI * y * j / height);
                for (int i = 0; i < numX; ++i) {
                    const double basis = std::cos(M_PI * x * i / width) * basisY;
                    const auto &c = colors[size_t(i + j * numX)];
                    r += c[0] * basis;
                    g += c[1] * basis;
                    b += c[2] * basis;
                }
            }
            line[x] = qRgb(linearToSrgb(r), linearToSrgb(g), linearToSrgb(b));
        }
    }
    return image;
}

} // namespace ncp::media
