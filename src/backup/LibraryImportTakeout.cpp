// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LibraryImportTakeout.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::backup::LibraryImportTakeout {

namespace {

/// Sidecars are small; anything bigger is not one.
constexpr quint64 maxSidecarSize = 1 << 20;
const QString supplementalSuffix = u"supplemental-metadata"_s;
/// Takeout cuts sidecar names longer than about 46 characters; the exact limit varied between exports.
constexpr qsizetype minTruncatedLength = 40;

/// Folders that are not albums although they are not year folders either.
const QSet<QString> &plainFolders()
{
    static const QSet<QString> folders{u"archive"_s, u"archiv"_s,   u"archives"_s, u"archivio"_s,
                                       u"archivo"_s, u"archief"_s, u"failed videos"_s};
    return folders;
}
/// The folder of the export that holds the others.
const QSet<QString> &rootFolders()
{
    static const QSet<QString> folders{u"google photos"_s, u"google fotos"_s, u"google foto"_s, u"fotky google"_s, u"takeout"_s};
    return folders;
}
/// The export's trash; deleted photos are not imported.
const QSet<QString> &trashFolders()
{
    static const QSet<QString> folders{u"trash"_s,   u"bin"_s,     u"papierkorb"_s, u"corbeille"_s, u"papelera"_s,
                                       u"cestino"_s, u"prullenbak"_s, u"kosz"_s,     u"lixeira"_s,   u"lixo"_s};
    return folders;
}

QString pathExtension(const QString &name)
{
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot > 0 ? name.mid(dot + 1) : QString();
}

QString deletingExtension(const QString &name)
{
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot > 0 ? name.left(dot) : name;
}

/// `IMG_1234(1)` → `IMG_1234`, `(1)`.
std::optional<std::pair<QString, QString>> splitCopySuffix(const QString &text)
{
    static const QRegularExpression copy(u"^(.+)(\\(\\d+\\))$"_s);
    const auto match = copy.match(text);
    if (!match.hasMatch())
        return std::nullopt;
    return std::pair{match.captured(1), match.captured(2)};
}

std::optional<QString> shortenedSidecar(const QHash<QString, QString> &sidecars, const QString &described)
{
    for (qsizetype length = described.size() - 1; length >= minTruncatedLength; --length) {
        const auto it = sidecars.constFind(described.left(length));
        if (it != sidecars.constEnd())
            return *it;
    }
    // Some exports leave the extension out: "IMG_1234.json".
    const QString withoutExtension = deletingExtension(described);
    if (withoutExtension != described) {
        const auto it = sidecars.constFind(withoutExtension);
        if (it != sidecars.constEnd())
            return *it;
    }
    return std::nullopt;
}

std::optional<double> number(const QJsonValue &value)
{
    if (!value.isDouble())
        return std::nullopt;
    const double d = value.toDouble();
    return std::isfinite(d) ? std::optional<double>(d) : std::nullopt;
}

std::optional<qint64> timestamp(const QJsonValue &value)
{
    qint64 result = 0;
    if (value.isString()) {
        bool ok = false;
        result = value.toString().toLongLong(&ok);
        if (!ok)
            return std::nullopt;
    } else if (value.isDouble()) {
        result = qint64(value.toDouble());
    } else {
        return std::nullopt;
    }
    return result > 0 ? std::optional<qint64>(result) : std::nullopt;
}

/// Takeout writes 0.0 for both coordinates of media without a position.
bool coordinates(const QJsonValue &value, LibraryImportMetadata &metadata)
{
    const QJsonObject geo = value.toObject();
    const auto latitude = number(geo.value(u"latitude"));
    const auto longitude = number(geo.value(u"longitude"));
    if (!latitude || !longitude)
        return false;
    if ((*latitude == 0 && *longitude == 0) || std::abs(*latitude) > 90 || std::abs(*longitude) > 180)
        return false;
    metadata.latitude = latitude;
    metadata.longitude = longitude;
    const auto altitude = number(geo.value(u"altitude"));
    if (altitude && *altitude != 0)
        metadata.altitude = altitude;
    return true;
}

bool isBelowRoot(const QString &folder)
{
    for (const auto &part : folder.split(u'/', Qt::SkipEmptyParts)) {
        if (rootFolders().contains(part.toLower()))
            return true;
    }
    return false;
}

} // namespace

const QStringList &editedSuffixes()
{
    static const QStringList suffixes{u"-edited"_s,     u"-effects"_s, u"-smile"_s,     u"-mix"_s,       u"-bearbeitet"_s, u"-bewerkt"_s,
                                      u"-modifié"_s,    u"-modificato"_s, u"-ha editado"_s, u"-editat"_s, u"-edytowane"_s, u"-編集済み"_s};
    return suffixes;
}

bool isSidecarName(const QString &name)
{
    return name.endsWith(u".json"_s, Qt::CaseInsensitive);
}

bool isYearFolder(const QString &name)
{
    static const QRegularExpression year(u"^\\D*(19|20)\\d{2}$"_s);
    return year.match(name).hasMatch();
}

Index index(const QStringList &names)
{
    Index sidecars;
    for (const auto &name : names) {
        if (!isSidecarName(name))
            continue;
        QString described = name.left(name.size() - 5);
        QString copySuffix;
        if (const auto split = splitCopySuffix(described)) {
            described = split->first;
            copySuffix = split->second;
        }
        // "IMG_1234.jpg.supplemental-metadata", possibly cut down to "IMG_1234.jpg.s".
        const qsizetype dot = described.lastIndexOf(u'.');
        if (dot >= 0) {
            const QString tail = described.mid(dot + 1);
            if (!tail.isEmpty() && supplementalSuffix.startsWith(tail))
                described = described.left(dot);
        }
        auto &bucket = sidecars[copySuffix];
        if (!bucket.contains(described))
            bucket.insert(described, name);
    }
    return sidecars;
}

QList<std::pair<QString, QString>> describedNames(const QString &mediaName)
{
    QList<std::pair<QString, QString>> candidates{{mediaName, QString()}};
    const QString ext = pathExtension(mediaName);
    QString base = ext.isEmpty() ? mediaName : mediaName.left(mediaName.size() - ext.size() - 1);
    const QString dotExt = ext.isEmpty() ? QString() : u'.' + ext;
    QString copySuffix;
    if (const auto split = splitCopySuffix(base)) {
        base = split->first;
        copySuffix = split->second;
        candidates.append({base + dotExt, copySuffix});
    }
    for (const auto &suffix : editedSuffixes()) {
        if (base.endsWith(suffix)) {
            base.chop(suffix.size());
            candidates.append({base + dotExt, copySuffix});
            break;
        }
    }
    const QString lower = ext.toLower();
    if (lower == u"mp4" || lower == u"mov") {
        for (const auto &picture : {u"HEIC"_s, u"heic"_s, u"JPG"_s, u"jpg"_s, u"JPEG"_s, u"jpeg"_s})
            candidates.append({base + u'.' + picture, copySuffix});
    }
    return candidates;
}

std::optional<QString> sidecar(const QString &mediaName, const Index &sidecars)
{
    auto described = describedNames(mediaName);
    // Exact names first: a truncated name may be shared by several files.
    for (const auto &[name, copySuffix] : described) {
        const auto bucket = sidecars.constFind(copySuffix);
        if (bucket != sidecars.constEnd()) {
            const auto it = bucket->constFind(name);
            if (it != bucket->constEnd())
                return *it;
        }
    }
    // Truncation may have cut off the copy suffix of the media name; the sidecar's suffix tells copies apart.
    std::stable_partition(described.begin(), described.end(), [](const auto &entry) { return !entry.second.isEmpty(); });
    for (const auto &[name, copySuffix] : described) {
        if (const auto found = shortenedSidecar(sidecars.value(copySuffix), name))
            return found;
    }
    return std::nullopt;
}

std::optional<Sidecar> read(const QByteArray &data)
{
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;
    const QJsonObject object = document.object();
    Sidecar result;
    auto &metadata = result.metadata;
    if (const auto seconds = timestamp(object.value(u"photoTakenTime").toObject().value(u"timestamp")))
        metadata.takenAt = double(*seconds);
    if (!coordinates(object.value(u"geoData"), metadata))
        coordinates(object.value(u"geoDataExif"), metadata);
    metadata.caption = object.value(u"description").toString().trimmed();
    metadata.favorite = object.value(u"favorited").toBool(false);
    metadata.hidden = object.value(u"archived").toBool(false);
    result.trashed = object.value(u"trashed").toBool(false);
    return result;
}

std::optional<QString> albumTitle(const QByteArray &data)
{
    QJsonObject object = QJsonDocument::fromJson(data).object();
    if (object.value(u"albumData").isObject())
        object = object.value(u"albumData").toObject();
    if (object.contains(u"photoTakenTime"))
        return std::nullopt;
    const QString title = object.value(u"title").toString().trimmed();
    if (title.isEmpty())
        return std::nullopt;
    return title;
}

LibraryImportFindings read(const LibraryImportFiles &files, const QList<int> &unclaimed, const std::atomic<bool> *cancel)
{
    LibraryImportFindings found;
    QHash<QString, int> seen;
    const auto &all = files.files();
    QMap<QString, QList<int>> byFolder;
    for (const int position : unclaimed)
        byFolder[all[size_t(position)].directory()].append(position);
    for (auto folderIt = byFolder.cbegin(); folderIt != byFolder.cend(); ++folderIt) {
        if (cancel && cancel->load())
            break;
        const QString &folder = folderIt.key();
        const QList<int> &positions = folderIt.value();
        const QString folderName = folder.section(u'/', -1);
        QList<int> media, jsons;
        QStringList names;
        QHash<QString, int> jsonByName;
        for (const int position : positions) {
            const auto &file = all[size_t(position)];
            if (LibraryImportFiles::kindOf(file.name()))
                media.append(position);
            else if (isSidecarName(file.name()) && file.size <= maxSidecarSize) {
                jsons.append(position);
                names.append(file.name());
                if (!jsonByName.contains(file.name()))
                    jsonByName.insert(file.name(), position);
            }
        }
        const Index sidecars = index(names);
        QHash<int, int> sidecarOf;
        for (const int position : media) {
            if (const auto name = sidecar(all[size_t(position)].name(), sidecars)) {
                const auto it = jsonByName.constFind(*name);
                if (it != jsonByName.constEnd())
                    sidecarOf.insert(position, *it);
            }
        }
        // A folder is Google's when it lies below the export's root or when a sidecar in it describes one of its photos.
        if (!isBelowRoot(folder) && sidecarOf.isEmpty())
            continue;
        for (const int position : positions) {
            found.claimed.insert(position);
            const auto &file = all[size_t(position)];
            if (!LibraryImportFiles::kindOf(file.name()) && !LibraryImportFiles::isDocumentExtension(file.extension()) &&
                !trashFolders().contains(folderName.toLower()))
                found.skip(LibraryImportSkip::UnsupportedType, file.name());
        }
        if (trashFolders().contains(folderName.toLower())) {
            for (const int position : media)
                found.skip(LibraryImportSkip::Deleted, all[size_t(position)].name());
            continue;
        }
        if (media.isEmpty())
            continue;
        // An album folder: one that describes itself with a title, or any other folder that is not a year folder, the
        // export's root or a special folder.
        QString album;
        const QString lower = folderName.toLower();
        const bool isPlain = isYearFolder(folderName) || plainFolders().contains(lower) || rootFolders().contains(lower);
        if (!isPlain) {
            QSet<int> used;
            for (const int json : sidecarOf)
                used.insert(json);
            for (const int json : jsons) {
                if (used.contains(json))
                    continue;
                if (const auto title = albumTitle(files.data(all[size_t(json)], maxSidecarSize))) {
                    album = *title;
                    break;
                }
            }
            if (album.isEmpty() && !folder.isEmpty())
                album = folderName;
        }
        if (!album.isEmpty())
            found.addAlbum(album, LibraryImportSource::GooglePhotos);
        std::sort(media.begin(), media.end(), [&](int a, int b) { return all[size_t(a)].name() < all[size_t(b)].name(); });
        for (const int position : media) {
            const auto &file = all[size_t(position)];
            LibraryImportMetadata metadata;
            bool described = false;
            if (sidecarOf.contains(position)) {
                if (const auto parsed = read(files.data(all[size_t(sidecarOf.value(position))], maxSidecarSize))) {
                    if (parsed->trashed) {
                        found.skip(LibraryImportSkip::Deleted, file.name());
                        continue;
                    }
                    metadata = parsed->metadata;
                    described = !metadata.isEmpty();
                }
            }
            LibraryImportItem item;
            item.file = position;
            item.name = file.name();
            item.size = file.size;
            item.kind = LibraryImportFiles::kindOf(file.name()).value_or(MediaKind::Image);
            item.source = LibraryImportSource::GooglePhotos;
            item.metadata = metadata;
            if (!album.isEmpty())
                item.albums = {album};
            item.id = LibraryImportItem::key(item.source, item.name, item.size, metadata.takenAt);
            if (found.add(item, seen) && !described)
                ++found.withoutDetails;
        }
    }
    return found;
}

} // namespace ncp::backup::LibraryImportTakeout
