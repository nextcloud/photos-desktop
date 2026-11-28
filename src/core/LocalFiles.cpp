// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalFiles.h"

#include "media/Decoders.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QTimeZone>
#include <QUrl>

#include <algorithm>

#ifdef NCP_HAVE_EXIV2
#include <exiv2/exiv2.hpp>
#endif

#ifdef NCP_HAVE_EXIV2
// Exiv2 0.27 (Ubuntu 24.04) and 0.28 differ: auto_ptr vs unique_ptr (compare with .get()), toLong() vs toInt64().
static long long ncpExivInt(const Exiv2::Exifdatum &datum)
{
#if EXIV2_TEST_VERSION(0, 28, 0)
    return datum.toInt64();
#else
    return datum.toLong();
#endif
}
#endif

using namespace Qt::StringLiterals;

namespace ncp::core::LocalFiles {

namespace {

const QStringList &extraPhotoSuffixes()
{
    static const QStringList suffixes{u"heic"_s, u"heif"_s, u"hif"_s, u"avif"_s, u"dng"_s, u"cr2"_s, u"cr3"_s, u"crw"_s,
                                      u"nef"_s,  u"nrw"_s,  u"arw"_s, u"srf"_s,  u"sr2"_s, u"raf"_s, u"orf"_s, u"rw2"_s,
                                      u"rwl"_s,  u"srw"_s,  u"pef"_s, u"x3f"_s,  u"3fr"_s, u"iiq"_s, u"erf"_s, u"mrw"_s,
                                      u"jxl"_s};
    return suffixes;
}

const QStringList &extraVideoSuffixes()
{
    static const QStringList suffixes{u"mov"_s, u"mp4"_s, u"m4v"_s, u"3gp"_s, u"mkv"_s, u"webm"_s, u"avi"_s, u"mts"_s,
                                      u"m2ts"_s};
    return suffixes;
}

QString mimeOf(const QString &fileName)
{
    static const QMimeDatabase database;
    return database.mimeTypeForFile(fileName, QMimeDatabase::MatchExtension).name();
}

bool isHidden(const QString &name)
{
    return name.startsWith(u'.');
}

/// "IMG_2" before "IMG_10", case-insensitive. Own comparison: QCollator's numeric mode depends on the platform's
/// collation backend (ICU or not) and is not available everywhere.
int naturalCompare(const QString &a, const QString &b)
{
    qsizetype i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            qsizetype ei = i, ej = j;
            while (ei < a.size() && a[ei].isDigit())
                ++ei;
            while (ej < b.size() && b[ej].isDigit())
                ++ej;
            // Compare the numbers by value: skip leading zeros, then length, then digits.
            qsizetype zi = i, zj = j;
            while (zi < ei - 1 && a[zi] == u'0')
                ++zi;
            while (zj < ej - 1 && b[zj] == u'0')
                ++zj;
            if (ei - zi != ej - zj)
                return ei - zi < ej - zj ? -1 : 1;
            for (qsizetype k = 0; k < ei - zi; ++k) {
                if (a[zi + k] != b[zj + k])
                    return a[zi + k] < b[zj + k] ? -1 : 1;
            }
            i = ei;
            j = ej;
            continue;
        }
        const QChar ca = a[i].toCaseFolded(), cb = b[j].toCaseFolded();
        if (ca != cb)
            return ca < cb ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < a.size())
        return 1;
    if (j < b.size())
        return -1;
    return 0;
}

void sortNaturally(QStringList &names)
{
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
        const int order = naturalCompare(QFileInfo(a).fileName(), QFileInfo(b).fileName());
        return order != 0 ? order < 0 : a < b;
    });
}

void addFolder(const QString &folder, const QString &subfolder, std::vector<UploadSource> &result)
{
    const QDir dir(folder);
    if (dir.exists(u".nomedia"_s))
        return;
    QStringList files = dir.entryList(QDir::Files | QDir::Readable, QDir::NoSort);
    QStringList folders = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable, QDir::NoSort);
    sortNaturally(files);
    sortNaturally(folders);
    for (const auto &name : files) {
        if (!isHidden(name) && isMedia(name))
            result.push_back({dir.filePath(name), subfolder});
    }
    for (const auto &name : folders) {
        if (isHidden(name))
            continue;
        const QFileInfo info(dir.filePath(name));
        if (info.isSymLink())
            continue; // no loops through links
        addFolder(info.filePath(), subfolder + u'/' + name, result);
    }
}

} // namespace

bool isMedia(const QString &fileName)
{
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    if (suffix.isEmpty())
        return false;
    if (extraPhotoSuffixes().contains(suffix) || extraVideoSuffixes().contains(suffix))
        return true;
    if (suffix == u"svg" || suffix == u"svgz" || suffix == u"ico" || suffix == u"xcf" || suffix == u"psd")
        return false;
    const QString mime = mimeOf(fileName);
    return mime.startsWith(u"image/") || mime.startsWith(u"video/");
}

bool isVideo(const QString &fileName)
{
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    return extraVideoSuffixes().contains(suffix) || mimeOf(fileName).startsWith(u"video/");
}

QString localPath(const QString &pathOrUrl)
{
    if (pathOrUrl.startsWith(u"file:"))
        return QUrl(pathOrUrl).toLocalFile();
    if (pathOrUrl.contains(u"://"))
        return {};
    return pathOrUrl;
}

std::vector<UploadSource> expandForUpload(const QStringList &pathsOrUrls)
{
    std::vector<UploadSource> result;
    for (const auto &entry : pathsOrUrls) {
        const QString path = localPath(entry);
        if (path.isEmpty())
            continue;
        const QFileInfo info(path);
        if (info.isDir()) {
            QString name = QDir(info.absoluteFilePath()).dirName();
            if (name.isEmpty() || name == u"/")
                name = u"Upload"_s; // a drive root
            addFolder(info.absoluteFilePath(), name, result);
        } else if (info.isFile() && isMedia(info.fileName())) {
            result.push_back({info.absoluteFilePath(), {}});
        }
    }
    // A file named twice (a file and its folder both dropped) is uploaded once.
    std::vector<UploadSource> unique;
    for (auto &source : result) {
        const bool seen = std::any_of(unique.begin(), unique.end(), [&](const UploadSource &s) { return s.path == source.path; });
        if (!seen)
            unique.push_back(std::move(source));
    }
    return unique;
}

QStringList neighbours(const QString &file)
{
    const QFileInfo info(file);
    const QDir dir = info.absoluteDir();
    QStringList result;
    for (const auto &name : dir.entryList(QDir::Files | QDir::Readable, QDir::NoSort)) {
        if ((!isHidden(name) && isMedia(name)) || name == info.fileName())
            result.append(dir.filePath(name));
    }
    sortNaturally(result);
    return result;
}

std::optional<QDateTime> captureTime(const QString &file)
{
#ifdef NCP_HAVE_EXIV2
    try {
        Exiv2::LogMsg::setLevel(Exiv2::LogMsg::mute);
        auto image = Exiv2::ImageFactory::open(QFile::encodeName(file).toStdString());
        if (!image.get())
            return std::nullopt;
        image->readMetadata();
        const Exiv2::ExifData &exif = image->exifData();
        for (const char *key : {"Exif.Photo.DateTimeOriginal", "Exif.Image.DateTimeOriginal", "Exif.Photo.DateTimeDigitized"}) {
            const auto it = exif.findKey(Exiv2::ExifKey(key));
            if (it == exif.end())
                continue;
            const QString text = QString::fromStdString(it->toString()).trimmed();
            QDateTime date = QDateTime::fromString(text.left(19), u"yyyy:MM:dd HH:mm:ss"_s);
            if (!date.isValid())
                continue;
            const auto offset = exif.findKey(Exiv2::ExifKey("Exif.Photo.OffsetTimeOriginal"));
            if (offset != exif.end()) {
                const QString o = QString::fromStdString(offset->toString()).trimmed(); // "+02:00"
                if (o.size() == 6 && (o[0] == u'+' || o[0] == u'-')) {
                    const int seconds = (o.mid(1, 2).toInt() * 3600 + o.mid(4, 2).toInt() * 60) * (o[0] == u'-' ? -1 : 1);
                    date.setTimeZone(QTimeZone::fromSecondsAheadOfUtc(seconds));
                }
            }
            return date;
        }
    } catch (const std::exception &) {
        // Not a format Exiv2 reads (videos, some RAWs), or a damaged file.
    }
#else
    Q_UNUSED(file)
#endif
    return std::nullopt;
}

QVariantMap fileInfo(const QString &file)
{
    const QFileInfo info(file);
    QVariantMap map{{u"name"_s, info.fileName()},
                    {u"folder"_s, QDir::toNativeSeparators(info.absolutePath())},
                    {u"path"_s, info.absoluteFilePath()},
                    {u"size"_s, double(info.size())},
                    {u"mimeType"_s, mimeOf(file)},
                    {u"isVideo"_s, isVideo(file)},
                    {u"date"_s, double(info.lastModified().toSecsSinceEpoch())},
                    {u"dateFromExif"_s, false}};
    if (!isVideo(file)) {
        QSize size = media::imageSize(file);
#ifdef NCP_HAVE_EXIV2
        try {
            Exiv2::LogMsg::setLevel(Exiv2::LogMsg::mute);
            auto image = Exiv2::ImageFactory::open(QFile::encodeName(file).toStdString());
            if (image.get()) {
                image->readMetadata();
                const Exiv2::ExifData &exif = image->exifData();
                auto text = [&exif](const char *key) -> QString {
                    const auto it = exif.findKey(Exiv2::ExifKey(key));
                    return it == exif.end() ? QString() : QString::fromStdString(it->print(&exif)).trimmed();
                };
                const QString make = text("Exif.Image.Make");
                QString model = text("Exif.Image.Model");
                if (!make.isEmpty() && !model.startsWith(make, Qt::CaseInsensitive))
                    model = make + u' ' + model;
                if (!model.trimmed().isEmpty())
                    map.insert(u"camera"_s, model.trimmed());
                const QString lens = text("Exif.Photo.LensModel");
                if (!lens.isEmpty())
                    map.insert(u"lens"_s, lens);
                QStringList exposure;
                for (const char *key : {"Exif.Photo.FNumber", "Exif.Photo.ExposureTime", "Exif.Photo.FocalLength"}) {
                    const QString value = text(key);
                    if (!value.isEmpty())
                        exposure.append(value);
                }
                const QString iso = text("Exif.Photo.ISOSpeedRatings");
                if (!iso.isEmpty())
                    exposure.append(u"ISO "_s + iso);
                if (!exposure.isEmpty())
                    map.insert(u"exposure"_s, exposure.join(u"  "_s));
                if (!size.isValid() && image->pixelWidth() > 0)
                    size = QSize(int(image->pixelWidth()), int(image->pixelHeight()));
                const auto orientation = exif.findKey(Exiv2::ExifKey("Exif.Image.Orientation"));
                if (orientation != exif.end() && ncpExivInt(*orientation) >= 5 && ncpExivInt(*orientation) <= 8)
                    size.transpose();
            }
        } catch (const std::exception &) {
        }
#endif
        if (size.isValid()) {
            map.insert(u"width"_s, size.width());
            map.insert(u"height"_s, size.height());
        }
        if (const auto taken = captureTime(file)) {
            map.insert(u"date"_s, double(taken->toSecsSinceEpoch()));
            map.insert(u"dateFromExif"_s, true);
        }
    }
    return map;
}

dav::Search presenceSearch(const net::ServerConnection &connection, const QStringList &folders, const QString &name,
                           qint64 size)
{
    namespace p = dav::prop;
    dav::Search search;
    search.select = {p::fileId, p::size, p::displayName, p::etag};
    for (const auto &folder : folders)
        search.scopes.append({connection.filesHref(folder)});
    if (search.scopes.isEmpty())
        search.scopes.append({connection.filesHref(u"/"_s)});
    search.condition = dav::Condition::all({dav::Condition::eq(p::displayName, name), dav::Condition::eq(p::size, QString::number(size))});
    search.limit = 5;
    return search;
}

std::optional<FileId> findOnServer(const net::ServerConnection &connection, const QStringList &folders,
                                   const QString &name, qint64 size, const net::CancelTokenPtr &cancel)
{
    const net::DavClient dav(connection, cancel);
    for (const auto &resource : dav.search(presenceSearch(connection, folders, name, size), 30'000)) {
        if (resource.isCollection())
            continue;
        if (resource.toInt64(dav::prop::size) != size)
            continue;
        if (const auto id = resource.toInt64(dav::prop::fileId))
            return *id;
    }
    return std::nullopt;
}

} // namespace ncp::core::LocalFiles
