// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalFiles.h"
#include "store/DesktopClient.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimeZone>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <mutex>

#ifdef NCP_HAVE_EXIV2
#include <exiv2/exiv2.hpp>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#ifndef FILE_ATTRIBUTE_RECALL_ON_OPEN
#define FILE_ATTRIBUTE_RECALL_ON_OPEN 0x00040000
#endif
#ifndef FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS
#define FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS 0x00400000
#endif
#endif

#ifdef Q_OS_MACOS
#include <sys/stat.h>
#ifndef SF_DATALESS
#define SF_DATALESS 0x40000000
#endif
#endif

using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace LocalFiles {

namespace {
const QHash<QString, QString> &mimeByExtension()
{
    // The timeline's types (Apple §5.3 defaults and extended lists) plus TIFF, JPEG XL and RAW (SPEC §7.17.1).
    static const QHash<QString, QString> map{
        {u"jpg"_s, u"image/jpeg"_s},
        {u"jpeg"_s, u"image/jpeg"_s},
        {u"jpe"_s, u"image/jpeg"_s},
        {u"png"_s, u"image/png"_s},
        {u"heic"_s, u"image/heic"_s},
        {u"heif"_s, u"image/heif"_s},
        {u"hif"_s, u"image/heif"_s},
        {u"webp"_s, u"image/webp"_s},
        {u"avif"_s, u"image/avif"_s},
        {u"gif"_s, u"image/gif"_s},
        {u"tif"_s, u"image/tiff"_s},
        {u"tiff"_s, u"image/tiff"_s},
        {u"jxl"_s, u"image/jxl"_s},
        {u"mp4"_s, u"video/mp4"_s},
        {u"mov"_s, u"video/quicktime"_s},
        {u"m4v"_s, u"video/x-m4v"_s},
        {u"webm"_s, u"video/webm"_s},
        {u"mkv"_s, u"video/x-matroska"_s},
        {u"3gp"_s, u"video/3gpp"_s},
        {u"mts"_s, u"video/mp2t"_s},
        {u"m2ts"_s, u"video/mp2t"_s},
        {u"avi"_s, u"video/x-msvideo"_s},
        // RAW (Apple's list in BackupMatcher.rawExtensions); the server maps them to image/x-dcraw.
        {u"dng"_s, u"image/x-dcraw"_s},
        {u"cr2"_s, u"image/x-dcraw"_s},
        {u"cr3"_s, u"image/x-dcraw"_s},
        {u"crw"_s, u"image/x-dcraw"_s},
        {u"nef"_s, u"image/x-dcraw"_s},
        {u"nrw"_s, u"image/x-dcraw"_s},
        {u"arw"_s, u"image/x-dcraw"_s},
        {u"srf"_s, u"image/x-dcraw"_s},
        {u"sr2"_s, u"image/x-dcraw"_s},
        {u"raf"_s, u"image/x-dcraw"_s},
        {u"orf"_s, u"image/x-dcraw"_s},
        {u"rw2"_s, u"image/x-dcraw"_s},
        {u"raw"_s, u"image/x-dcraw"_s},
        {u"rwl"_s, u"image/x-dcraw"_s},
        {u"pef"_s, u"image/x-dcraw"_s},
        {u"srw"_s, u"image/x-dcraw"_s},
        {u"x3f"_s, u"image/x-dcraw"_s},
        {u"3fr"_s, u"image/x-dcraw"_s},
        {u"erf"_s, u"image/x-dcraw"_s},
        {u"kdc"_s, u"image/x-dcraw"_s},
        {u"dcr"_s, u"image/x-dcraw"_s},
        {u"mos"_s, u"image/x-dcraw"_s},
        {u"mrw"_s, u"image/x-dcraw"_s},
        {u"iiq"_s, u"image/x-dcraw"_s},
        {u"gpr"_s, u"image/x-dcraw"_s}};
    return map;
}

QString extensionOf(const QString &fileName)
{
    const qsizetype dot = fileName.lastIndexOf(u'.');
    return dot > 0 ? fileName.mid(dot + 1).toLower() : QString();
}

QString baseOf(const QString &fileName)
{
    const qsizetype dot = fileName.lastIndexOf(u'.');
    return dot > 0 ? fileName.left(dot) : fileName;
}

Qt::CaseSensitivity pathCase()
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}
} // namespace

std::optional<MediaKind> kindOf(const QString &fileName)
{
    const QString mime = mimeByExtension().value(extensionOf(fileName));
    if (mime.isEmpty())
        return std::nullopt;
    return mime.startsWith(u"video/") ? MediaKind::Video : MediaKind::Image;
}

bool isSidecar(const QString &fileName)
{
    const QString ext = extensionOf(fileName);
    return ext == u"xmp" || ext == u"aae";
}

bool isExcludedFileName(const QString &fileName)
{
    if (fileName.startsWith(u'.') || fileName.startsWith(u"~$") || fileName.startsWith(u".~lock"))
        return true;
    static const QSet<QString> extensions{u"part"_s, u"partial"_s, u"tmp"_s, u"temp"_s, u"crdownload"_s,
                                          u"download"_s, u"nextcloud"_s, u"owncloud"_s, u"!sync"_s};
    if (extensions.contains(extensionOf(fileName)))
        return true;
    static const QSet<QString> names{u"thumbs.db"_s, u"desktop.ini"_s, u".ds_store"_s};
    return names.contains(fileName.toLower());
}

bool isExcludedFolderName(const QString &folderName)
{
    if (folderName.startsWith(u'.'))
        return true;
    const QString lower = folderName.toLower();
    static const QSet<QString> names{u"$recycle.bin"_s, u"system volume information"_s, u"@eadir"_s, u"#recycle"_s,
                                     u"#snapshot"_s,    u"lost+found"_s};
    if (names.contains(lower))
        return true;
    // Catalog data of photo applications: previews, caches, libraries that are packages on the Mac.
    static const QStringList suffixes{u".lrdata"_s, u".lrlibrary"_s, u".photoslibrary"_s, u".photolibrary"_s,
                                      u".aplibrary"_s, u".migratedphotolibrary"_s, u".cocatalogdb"_s};
    return std::any_of(suffixes.begin(), suffixes.end(), [&](const QString &s) { return lower.endsWith(s); });
}

bool isOnlineOnly(const QString &path)
{
#if defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(path);
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return false;
    return (attributes & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE)) != 0;
#elif defined(Q_OS_MACOS)
    struct stat info;
    if (lstat(QFile::encodeName(path).constData(), &info) != 0)
        return false;
    return (info.st_flags & SF_DATALESS) != 0;
#else
    Q_UNUSED(path)
    return false;
#endif
}

QString sha256(const QString &path, const std::atomic<bool> *cancel)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer;
    while (!file.atEnd()) {
        if (cancel && cancel->load())
            return {};
        buffer = file.read(4 * 1024 * 1024);
        if (buffer.isEmpty() && file.error() != QFile::NoError)
            return {};
        hash.addData(buffer);
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool isStable(double mtime, double now)
{
    return now - mtime >= stableSeconds;
}

std::vector<SuggestedFolder> suggestedFolders()
{
    std::vector<SuggestedFolder> result;
    const QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    auto add = [&](const QString &path, const QString &label, bool selected) {
        if (!path.isEmpty() && QFileInfo(path).isDir())
            result.push_back({QDir::cleanPath(path), label, selected});
    };
#ifdef Q_OS_WIN
    add(pictures + u"/Camera Roll"_s, QCoreApplication::translate("Backup", "Camera Roll"), true);
    add(pictures + u"/Screenshots"_s, QCoreApplication::translate("Backup", "Screenshots"), false);
    for (const char *variable : {"OneDrive", "OneDriveConsumer"}) {
        const QString oneDrive = qEnvironmentVariable(variable);
        if (!oneDrive.isEmpty()) {
            add(oneDrive + u"/Pictures/Camera Roll"_s, QCoreApplication::translate("Backup", "OneDrive Camera Roll"), true);
            break;
        }
    }
    add(pictures + u"/iCloud Photos"_s, QCoreApplication::translate("Backup", "iCloud Photos"), true);
#else
    // Linux: the XDG pictures folder (QStandardPaths reads user-dirs.dirs). The Mac (development only): ~/Pictures.
    add(pictures, QCoreApplication::translate("Backup", "Pictures"), true);
#endif
    // Duplicates (OneDrive and Consumer pointing at one folder) are offered once.
    std::vector<SuggestedFolder> unique;
    for (const auto &folder : result) {
        if (std::none_of(unique.begin(), unique.end(), [&](const SuggestedFolder &f) { return f.path == folder.path; }))
            unique.push_back(folder);
    }
    return unique;
}

bool isWithin(const QString &path, const QString &folder)
{
    if (folder.isEmpty())
        return false;
    const QString p = QDir::cleanPath(path);
    const QString f = QDir::cleanPath(folder);
    if (p.compare(f, pathCase()) == 0)
        return true;
    return p.startsWith(f.endsWith(u'/') ? f : f + u'/', pathCase());
}

std::vector<LocalFile> walk(const WalkOptions &options)
{
    std::vector<LocalFile> result;
    const QString root = QDir::cleanPath(options.root);
    if (!QFileInfo(root).isDir())
        return result;
    QStringList pending{root};
    while (!pending.isEmpty()) {
        if (options.cancel && options.cancel->load())
            return {};
        const QString folder = pending.takeLast();
        const bool synced = std::any_of(options.syncFolders.begin(), options.syncFolders.end(),
                                        [&](const QString &s) { return isWithin(folder, s); });
        // No hidden entries (dot files, Windows' hidden attribute), no symbolic links to folders (loops).
        const QFileInfoList entries = QDir(folder).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::System,
                                                                  QDir::Name);
        QHash<QString, QStringList> sidecarsByBase;
        std::vector<LocalFile> files;
        for (const QFileInfo &entry : entries) {
            const QString name = entry.fileName();
            if (entry.isDir()) {
                if (entry.isSymLink() || isExcludedFolderName(name))
                    continue;
                const QString path = entry.absoluteFilePath();
                if (std::any_of(options.excludedRoots.begin(), options.excludedRoots.end(),
                                [&](const QString &r) { return isWithin(path, r); }))
                    continue;
                pending.append(path);
                continue;
            }
            if (isExcludedFileName(name))
                continue;
            if (isSidecar(name)) {
                sidecarsByBase[baseOf(name).toLower()].append(entry.absoluteFilePath());
                continue;
            }
            const auto kind = kindOf(name);
            if (!kind || (*kind == MediaKind::Image && !options.photos) || (*kind == MediaKind::Video && !options.videos))
                continue;
            LocalFile file;
            file.sourceId = options.sourceId;
            file.absolutePath = entry.absoluteFilePath();
            file.relativePath = QDir(root).relativeFilePath(file.absolutePath);
            file.size = entry.size();
            file.mtime = double(entry.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()) / 1000.0;
            file.kind = *kind;
            file.syncedByDesktopClient = synced;
            file.onlineOnly = !synced && isOnlineOnly(file.absolutePath);
            files.push_back(std::move(file));
        }
        for (auto &file : files) {
            // `IMG_1234.xmp` and `IMG_1234.JPG.xmp` both belong to `IMG_1234.JPG`.
            const QString base = baseOf(file.name()).toLower();
            file.sidecars = sidecarsByBase.value(base) + sidecarsByBase.value(file.name().toLower());
            result.push_back(std::move(file));
        }
    }
    std::sort(result.begin(), result.end(), [](const LocalFile &a, const LocalFile &b) { return a.relativePath < b.relativePath; });
    return result;
}

QStringList folders(const QString &root, const QStringList &excludedRoots, int limit)
{
    QStringList result;
    QStringList pending{QDir::cleanPath(root)};
    while (!pending.isEmpty() && result.size() < limit) {
        const QString folder = pending.takeLast();
        result.append(folder);
        for (const QFileInfo &entry : QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (entry.isSymLink() || isExcludedFolderName(entry.fileName()))
                continue;
            const QString path = entry.absoluteFilePath();
            if (std::any_of(excludedRoots.begin(), excludedRoots.end(), [&](const QString &r) { return isWithin(path, r); }))
                continue;
            pending.append(path);
        }
    }
    return result;
}

} // namespace LocalFiles

// MARK: - Desktop client

namespace DesktopClient {

QString configPath()
{
    return store::DesktopClient::defaultConfigPath(); // server-verify: the same file as the session's local copies
}

QStringList syncFolders(const QString &configFile)
{
    QStringList result;
    if (configFile.isEmpty() || !QFile::exists(configFile))
        return result;
    QSettings settings(configFile, QSettings::IniFormat);
    settings.beginGroup(u"Accounts"_s);
    static const QRegularExpression key(u"^\\d+/(Folders|FoldersWithPlaceholders|Multifolders)/[^/]+/localPath$"_s);
    for (const QString &name : settings.allKeys()) {
        if (!key.match(name).hasMatch())
            continue;
        QString path = QDir::fromNativeSeparators(settings.value(name).toString());
        if (path.endsWith(u'/') && path.size() > 1)
            path.chop(1);
        if (!path.isEmpty() && !result.contains(path))
            result.append(path);
    }
    return result;
}

QString syncFolderOf(const QString &path, const QStringList &folders)
{
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    for (const QString &folder : folders) {
        if (LocalFiles::isWithin(clean, folder))
            return folder;
    }
    return {};
}

} // namespace DesktopClient

// MARK: - Media info

namespace {
#ifdef NCP_HAVE_EXIV2
void initializeExiv2()
{
    static std::once_flag once;
    std::call_once(once, [] {
        // XMP parsing is not thread-safe until initialised once (Exiv2 docs).
        Exiv2::XmpParser::initialize();
#if defined(EXV_ENABLE_BMFF) && !EXIV2_TEST_VERSION(0, 28, 0)
        // HEIC/AVIF/CR3 (always on from Exiv2 0.28).
        Exiv2::enableBMFF(true);
#endif
    });
}
#endif

void pixelSizeFromReader(const QString &path, MediaInfo &info)
{
    QImageReader reader(path);
    const QSize size = reader.size();
    if (!size.isValid())
        return;
    const bool rotated = reader.transformation() & QImageIOHandler::TransformationRotate90;
    info.pixelWidth = rotated ? size.height() : size.width();
    info.pixelHeight = rotated ? size.width() : size.height();
}
} // namespace

bool MediaInfo::hasExiv2()
{
#ifdef NCP_HAVE_EXIV2
    return true;
#else
    return false;
#endif
}

std::optional<double> MediaInfo::parseExifTime(const QString &text, const QString &offset)
{
    const QString trimmed = text.trimmed().left(19);
    QDateTime local = QDateTime::fromString(trimmed, u"yyyy:MM:dd HH:mm:ss"_s);
    if (!local.isValid())
        local = QDateTime::fromString(trimmed, u"yyyy-MM-dd HH:mm:ss"_s);
    if (!local.isValid() || local.date().year() < 1900)
        return std::nullopt;
    static const QRegularExpression offsetPattern(u"^([+-])(\\d{2}):?(\\d{2})$"_s);
    const auto m = offsetPattern.match(offset.trimmed());
    if (m.hasMatch()) {
        const int seconds = (m.captured(2).toInt() * 3600 + m.captured(3).toInt() * 60) * (m.captured(1) == u"-" ? -1 : 1);
        const QDateTime zoned(local.date(), local.time(), QTimeZone::fromSecondsAheadOfUtc(seconds));
        return double(zoned.toSecsSinceEpoch());
    }
    const QDateTime zoned(local.date(), local.time(), QTimeZone::systemTimeZone());
    return double(zoned.toSecsSinceEpoch());
}

std::optional<double> MediaInfo::timeFromName(const QString &fileName)
{
    // Camera and phone names: IMG_20240501_123045, PXL_20240501_123045123, 20240501_123045, 2024-05-01 12.30.45,
    // Screenshot_2024-05-01-12-30-45.
    static const QRegularExpression full(
        u"(?<![0-9])((?:19|20)\\d{2})[-_.]?(\\d{2})[-_.]?(\\d{2})[ _T-]+(\\d{2})[-_.: ]?(\\d{2})[-_.: ]?(\\d{2})"_s);
    // The Files app's scheme: `24-05-01 12-30-45 1234`.
    static const QRegularExpression files(u"^(?:\\D+ )?(\\d{2})-(\\d{2})-(\\d{2}) (\\d{2})-(\\d{2})-(\\d{2})(?:\\D|$)"_s);
    const QString base = fileName.section(u'/', -1);
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (const auto m = full.match(base); m.hasMatch()) {
        y = m.captured(1).toInt();
        mo = m.captured(2).toInt();
        d = m.captured(3).toInt();
        h = m.captured(4).toInt();
        mi = m.captured(5).toInt();
        s = m.captured(6).toInt();
    } else if (const auto f = files.match(base); f.hasMatch()) {
        y = 2000 + f.captured(1).toInt();
        mo = f.captured(2).toInt();
        d = f.captured(3).toInt();
        h = f.captured(4).toInt();
        mi = f.captured(5).toInt();
        s = f.captured(6).toInt();
    } else {
        return std::nullopt;
    }
    const QDate date(y, mo, d);
    const QTime time(h, mi, s);
    if (!date.isValid() || !time.isValid())
        return std::nullopt;
    return double(QDateTime(date, time, QTimeZone::systemTimeZone()).toSecsSinceEpoch());
}

std::optional<double> MediaInfo::quickTimeCreation(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    // Walks boxes: `moov` at the top level, `mvhd` inside it.
    auto findBox = [&file](qint64 start, qint64 end, const char *type) -> std::optional<std::pair<qint64, qint64>> {
        qint64 position = start;
        while (position + 8 <= end) {
            if (!file.seek(position))
                return std::nullopt;
            const QByteArray header = file.read(16);
            if (header.size() < 8)
                return std::nullopt;
            qint64 size = qFromBigEndian<quint32>(header.constData());
            qint64 headerSize = 8;
            if (size == 1 && header.size() >= 16) {
                size = qint64(qFromBigEndian<quint64>(header.constData() + 8));
                headerSize = 16;
            } else if (size == 0) {
                size = end - position;
            }
            if (size < headerSize)
                return std::nullopt;
            if (header.mid(4, 4) == QByteArray(type))
                return std::make_pair(position + headerSize, position + size);
            position += size;
        }
        return std::nullopt;
    };
    const auto moov = findBox(0, file.size(), "moov");
    if (!moov)
        return std::nullopt;
    const auto mvhd = findBox(moov->first, moov->second, "mvhd");
    if (!mvhd || !file.seek(mvhd->first))
        return std::nullopt;
    const QByteArray body = file.read(12);
    if (body.size() < 8)
        return std::nullopt;
    const int version = quint8(body.at(0));
    quint64 created = 0;
    if (version == 1 && body.size() >= 12)
        created = qFromBigEndian<quint64>(body.constData() + 4);
    else
        created = qFromBigEndian<quint32>(body.constData() + 4);
    constexpr quint64 epochOffset = 2'082'844'800; // 1904-01-01 → 1970-01-01
    if (created <= epochOffset + 86'400)
        return std::nullopt;
    return double(created - epochOffset);
}

MediaInfo MediaInfo::read(const QString &path, MediaKind kind, double mtime)
{
    MediaInfo info;
    if (kind == MediaKind::Image) {
#ifdef NCP_HAVE_EXIV2
        initializeExiv2();
        try {
            auto image = Exiv2::ImageFactory::open(std::string(QFile::encodeName(path).constData()));
            if (image.get()) { // .get(): Exiv2 0.27 returns an auto_ptr
                image->readMetadata();
                const Exiv2::ExifData &exif = image->exifData();
                auto value = [&exif](const char *key) -> QString {
                    const auto it = exif.findKey(Exiv2::ExifKey(key));
                    return it == exif.end() ? QString() : QString::fromStdString(it->toString());
                };
                // DateTimeOriginal only, then the name, then the mtime: the order the server's Photos app uses
                // (OriginalDateTimeMetadataProvider), so both sides arrive at the same capture second.
                const std::optional<double> captured =
                    parseExifTime(value("Exif.Photo.DateTimeOriginal"), value("Exif.Photo.OffsetTimeOriginal"));
                if (captured) {
                    info.captureTime = *captured;
                    info.captureSource = u"exif"_s;
                }
                int width = value("Exif.Photo.PixelXDimension").toInt();
                int height = value("Exif.Photo.PixelYDimension").toInt();
                if (width <= 0 || height <= 0) {
                    width = int(image->pixelWidth());
                    height = int(image->pixelHeight());
                }
                if (width > 0 && height > 0) {
                    const int orientation = value("Exif.Image.Orientation").toInt();
                    const bool rotated = orientation >= 5 && orientation <= 8;
                    info.pixelWidth = rotated ? height : width;
                    info.pixelHeight = rotated ? width : height;
                }
            }
        } catch (const std::exception &) {
            // Not readable by Exiv2: the fallbacks below.
        }
#endif
        if (!info.pixelWidth)
            pixelSizeFromReader(path, info);
    } else if (const auto created = quickTimeCreation(path)) {
        info.captureTime = *created;
        info.captureSource = u"quicktime"_s;
    }
    if (info.captureSource.isEmpty()) {
        if (const auto named = timeFromName(path)) {
            info.captureTime = *named;
            info.captureSource = u"name"_s;
        } else {
            info.captureTime = std::floor(mtime);
            info.captureSource = u"mtime"_s;
        }
    }
    return info;
}

} // namespace ncp::backup
