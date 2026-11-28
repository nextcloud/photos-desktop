// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LibraryImportPlan.h"

#include "LibraryImportICloud.h"
#include "LibraryImportTakeout.h"

#include <QCryptographicHash>
#include <QDateTime>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::backup {

QString folderName(LibraryImportSource source)
{
    switch (source) {
    case LibraryImportSource::GooglePhotos: return u"Google Photos"_s;
    case LibraryImportSource::ICloudPhotos: return u"iCloud Photos"_s;
    case LibraryImportSource::Files: return u"Imported"_s;
    }
    return u"Imported"_s;
}

QString toString(LibraryImportSource source)
{
    switch (source) {
    case LibraryImportSource::GooglePhotos: return u"googlePhotos"_s;
    case LibraryImportSource::ICloudPhotos: return u"iCloudPhotos"_s;
    case LibraryImportSource::Files: return u"files"_s;
    }
    return u"files"_s;
}

QString toString(LibraryImportSkip reason)
{
    switch (reason) {
    case LibraryImportSkip::Deleted: return u"deleted"_s;
    case LibraryImportSkip::UnsupportedType: return u"unsupportedType"_s;
    case LibraryImportSkip::ListedWithoutFile: return u"listedWithoutFile"_s;
    case LibraryImportSkip::UnreadableArchive: return u"unreadableArchive"_s;
    }
    return {};
}

static int rank(LibraryImportMetadata::TimeSource source)
{
    return source == LibraryImportMetadata::TimeSource::Capture ? 2 : 1;
}

void LibraryImportMetadata::merge(const LibraryImportMetadata &other)
{
    if (other.takenAt && (!takenAt || rank(other.timeSource) > rank(timeSource))) {
        takenAt = other.takenAt;
        timeSource = other.timeSource;
    }
    if (!hasLocation() && other.hasLocation()) {
        latitude = other.latitude;
        longitude = other.longitude;
        altitude = other.altitude;
    }
    if (caption.isEmpty())
        caption = other.caption;
    favorite = favorite || other.favorite;
    hidden = hidden || other.hidden;
}

QString LibraryImportItem::key(LibraryImportSource source, const QString &name, quint64 size, std::optional<double> takenAt)
{
    return toString(source) + u'|' + name.toLower() + u'|' + QString::number(size) + u'|' +
           (takenAt ? QString::number(qint64(*takenAt)) : u"-"_s);
}

quint64 LibraryImportPlan::totalBytes() const
{
    quint64 total = 0;
    for (const auto &item : items)
        total += item.size;
    return total;
}

int LibraryImportPlan::photoCount() const
{
    return int(std::count_if(items.begin(), items.end(), [](const auto &item) { return item.kind == MediaKind::Image; }));
}

int LibraryImportPlan::videoCount() const
{
    return int(items.size()) - photoCount();
}

int LibraryImportPlan::skippedTotal() const
{
    int total = 0;
    for (const int count : skipped)
        total += count;
    return total;
}

QList<std::pair<LibraryImportSource, int>> LibraryImportPlan::sources() const
{
    QHash<int, int> counts;
    for (const auto &item : items)
        ++counts[int(item.source)];
    QList<std::pair<LibraryImportSource, int>> result;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        result.append({LibraryImportSource(it.key()), it.value()});
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return a.second != b.second ? a.second > b.second : int(a.first) < int(b.first);
    });
    return result;
}

std::optional<std::pair<int, int>> LibraryImportPlan::years() const
{
    std::optional<std::pair<int, int>> result;
    for (const auto &item : items) {
        if (!item.metadata.takenAt)
            continue;
        const int year = QDateTime::fromSecsSinceEpoch(qint64(*item.metadata.takenAt)).date().year();
        if (!result)
            result = {year, year};
        result->first = std::min(result->first, year);
        result->second = std::max(result->second, year);
    }
    return result;
}

void LibraryImportPlan::computeKey()
{
    QStringList ids;
    ids.reserve(qsizetype(items.size()));
    for (const auto &item : items)
        ids.append(item.id);
    ids.sort();
    key = QString::fromLatin1(QCryptographicHash::hash(ids.join(u'\n').toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
}

void LibraryImportFindings::skip(LibraryImportSkip reason, const QString &name, int count)
{
    skipped[int(reason)] += count;
    auto &examples = skippedExamples[int(reason)];
    if (examples.size() < 5)
        examples.append(name);
}

void LibraryImportFindings::addAlbum(const QString &title, LibraryImportSource source)
{
    for (const auto &album : albums) {
        if (album.title == title)
            return;
    }
    albums.append({title, source});
}

bool LibraryImportFindings::add(const LibraryImportItem &item, QHash<QString, int> &index)
{
    const auto it = index.constFind(item.id);
    if (it != index.constEnd()) {
        ++duplicates;
        auto &existing = items[size_t(*it)];
        for (const auto &album : item.albums) {
            if (!existing.albums.contains(album))
                existing.albums.append(album);
        }
        existing.metadata.merge(item.metadata);
        return false;
    }
    index.insert(item.id, int(items.size()));
    items.push_back(item);
    return true;
}

namespace LibraryImportPlanner {

LibraryImportFindings plainFiles(const LibraryImportFiles &files, const QList<int> &unclaimed)
{
    LibraryImportFindings found;
    QHash<QString, int> seen;
    const auto &all = files.files();
    for (const int position : unclaimed) {
        const auto &file = all[size_t(position)];
        if (file.name().startsWith(u'.'))
            continue;
        const auto kind = LibraryImportFiles::kindOf(file.name());
        if (!kind) {
            if (!LibraryImportFiles::isDocumentExtension(file.extension()))
                found.skip(LibraryImportSkip::UnsupportedType, file.name());
            continue;
        }
        found.claimed.insert(position);
        ++found.withoutDetails;
        LibraryImportItem item;
        item.file = position;
        item.name = file.name();
        item.size = file.size;
        item.kind = *kind;
        item.source = LibraryImportSource::Files;
        item.id = LibraryImportItem::key(item.source, file.path, item.size, std::nullopt);
        found.add(item, seen);
    }
    return found;
}

int mergeAcrossSources(std::vector<LibraryImportItem> &items)
{
    std::vector<LibraryImportItem> result;
    result.reserve(items.size());
    QHash<QString, int> byNameSize;
    QHash<QString, QList<int>> bySizeMinute;
    int merged = 0;
    auto minuteKey = [](const LibraryImportItem &item) {
        return QString::number(int(item.kind)) + u'|' + QString::number(item.size) + u'|' +
               QString::number(qint64(*item.metadata.takenAt) / 60);
    };
    for (auto &item : items) {
        const QString nameKey = item.name.toLower() + u'|' + QString::number(item.size);
        std::optional<int> existing;
        if (const auto it = byNameSize.constFind(nameKey); it != byNameSize.constEnd() && result[size_t(*it)].source != item.source)
            existing = *it;
        if (!existing && item.metadata.takenAt) {
            for (const int index : bySizeMinute.value(minuteKey(item))) {
                const auto &other = result[size_t(index)];
                if (other.source == item.source || !other.metadata.takenAt)
                    continue;
                // Both to the second: the second must agree; Apple's minute times only give the minute.
                if (item.metadata.timeSource == LibraryImportMetadata::TimeSource::Capture &&
                    other.metadata.timeSource == LibraryImportMetadata::TimeSource::Capture &&
                    qint64(*other.metadata.takenAt) != qint64(*item.metadata.takenAt))
                    continue;
                existing = index;
                break;
            }
        }
        if (existing) {
            ++merged;
            LibraryImportItem kept = result[size_t(*existing)];
            LibraryImportItem other = item;
            if (rank(item.metadata.timeSource) > rank(kept.metadata.timeSource) && item.metadata.takenAt)
                std::swap(kept, other);
            kept.metadata.merge(other.metadata);
            for (const auto &album : other.albums) {
                if (!kept.albums.contains(album))
                    kept.albums.append(album);
            }
            kept.alsoIn |= (1 << int(other.source)) | other.alsoIn;
            kept.alsoIn &= ~(1 << int(kept.source));
            result[size_t(*existing)] = kept;
            continue;
        }
        const int index = int(result.size());
        result.push_back(item);
        byNameSize.insert(nameKey, index);
        if (item.metadata.takenAt)
            bySizeMinute[minuteKey(item)].append(index);
    }
    items = std::move(result);
    return merged;
}

LibraryImportPlan plan(const LibraryImportFiles &files, const QStringList &problems, const std::atomic<bool> *cancel)
{
    QList<int> unclaimed;
    unclaimed.reserve(qsizetype(files.files().size()));
    for (int i = 0; i < int(files.files().size()); ++i)
        unclaimed.append(i);
    QList<LibraryImportFindings> findings;
    auto take = [&](LibraryImportFindings found) {
        if (!found.claimed.isEmpty())
            unclaimed.removeIf([&](int position) { return found.claimed.contains(position); });
        findings.append(std::move(found));
    };
    // Apple's CSV files claim their folders; Google's sidecars and folders next; any other photo is a plain file.
    take(LibraryImportICloud::read(files, unclaimed, cancel));
    take(LibraryImportTakeout::read(files, unclaimed, cancel));
    take(plainFiles(files, unclaimed));

    LibraryImportPlan plan;
    for (const auto &problem : problems) {
        plan.skipped[int(LibraryImportSkip::UnreadableArchive)] += 1;
        if (plan.skippedExamples[int(LibraryImportSkip::UnreadableArchive)].size() < 5)
            plan.skippedExamples[int(LibraryImportSkip::UnreadableArchive)].append(problem);
    }
    for (const auto &found : findings) {
        plan.items.insert(plan.items.end(), found.items.begin(), found.items.end());
        for (const auto &album : found.albums) {
            if (!plan.albums.contains(album))
                plan.albums.append(album);
        }
        for (auto it = found.skipped.cbegin(); it != found.skipped.cend(); ++it)
            plan.skipped[it.key()] += it.value();
        for (auto it = found.skippedExamples.cbegin(); it != found.skippedExamples.cend(); ++it) {
            auto &examples = plan.skippedExamples[it.key()];
            examples = (examples + it.value()).mid(0, 5);
        }
        plan.duplicatesInExport += found.duplicates;
        plan.withoutDetails += found.withoutDetails;
    }
    plan.duplicatesAcrossSources = mergeAcrossSources(plan.items);
    std::stable_sort(plan.items.begin(), plan.items.end(), [](const auto &a, const auto &b) {
        const double ta = a.metadata.takenAt.value_or(0), tb = b.metadata.takenAt.value_or(0);
        return ta != tb ? ta < tb : a.id < b.id;
    });
    plan.computeKey();
    return plan;
}

} // namespace LibraryImportPlanner

} // namespace ncp::backup
