// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Cleanup.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <map>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace Cleanup {

namespace {
/// Names given to screenshots and screen recordings by common systems (EN/DE/FR/ES/NL); separators may be a space,
/// `_`, `-` or nothing; `.{1,3}` covers the different apostrophes and decomposed accents.
bool matches(const QString &name, const QStringList &patterns)
{
    const QString normalized = name.normalized(QString::NormalizationForm_C);
    for (const auto &pattern : patterns) {
        if (QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption).match(normalized).hasMatch())
            return true;
    }
    return false;
}

const QStringList &screenshotNames()
{
    static const QStringList names{u"screen[ _-]?shot"_s, u"bildschirmfoto"_s, u"capture d.{1,3}cran"_s,
                                   u"captura de pantalla"_s, u"schermafbeelding"_s};
    return names;
}

const QStringList &screenRecordingNames()
{
    static const QStringList names{u"screen[ _-]?record"_s, u"screencast"_s, u"bildschirmaufnahme"_s,
                                   u"enregistrement de l.{1,3}cran"_s, u"grabaci.{1,2}n de pantalla"_s, u"schermopname"_s};
    return names;
}
} // namespace

qint64 Candidates::totalBytes() const
{
    qint64 total = 0;
    for (const auto &item : items)
        total += item.size;
    return total;
}

bool isPhoneScreenSize(int width, int height)
{
    // Common phone screens in pixels, portrait (the web app's table).
    static const QSet<QPair<int, int>> sizes{
        // iPhone
        {640, 1136}, {750, 1334}, {828, 1792}, {1080, 2340}, {1125, 2436}, {1170, 2532}, {1179, 2556}, {1206, 2622},
        {1242, 2208}, {1242, 2688}, {1284, 2778}, {1290, 2796}, {1320, 2868},
        // Android
        {720, 1280}, {720, 1600}, {1080, 1920}, {1080, 2160}, {1080, 2280}, {1080, 2400}, {1440, 2560}, {1440, 2960},
        {1440, 3040}, {1440, 3120}, {1440, 3200}};
    return sizes.contains({std::min(width, height), std::max(width, height)});
}

bool isScreenshot(const MediaItem &item)
{
    if (item.kind != MediaKind::Image)
        return false;
    if (matches(item.name, screenshotNames()))
        return true;
    if (item.mimeType.toLower() != u"image/png" || item.hasLocation() || !item.width || !item.height)
        return false;
    return isPhoneScreenSize(*item.width, *item.height);
}

bool isScreenRecording(const MediaItem &item)
{
    return item.kind == MediaKind::Video && matches(item.name, screenRecordingNames());
}

bool isLargeVideo(const MediaItem &item, qint64 threshold)
{
    return item.kind == MediaKind::Video && item.size > threshold;
}

std::optional<Category> category(const MediaItem &item, qint64 threshold)
{
    if (isScreenshot(item))
        return Category::Screenshots;
    if (isScreenRecording(item))
        return Category::ScreenRecordings;
    if (isLargeVideo(item, threshold))
        return Category::LargeVideos;
    return std::nullopt;
}

std::vector<Candidates> candidates(const std::vector<MediaItem> &items, qint64 threshold)
{
    std::map<int, std::vector<MediaItem>> buckets;
    for (const auto &item : items) {
        if (!item.permissions.canDelete() || item.isLivePhotoVideo || item.isArchived)
            continue;
        if (const auto c = category(item, threshold))
            buckets[int(*c)].push_back(item);
    }
    std::vector<Candidates> result;
    for (auto &[key, members] : buckets) {
        std::sort(members.begin(), members.end(), [](const MediaItem &a, const MediaItem &b) {
            return a.size != b.size ? a.size > b.size : a.fileId < b.fileId;
        });
        result.push_back({Category(key), std::move(members)});
    }
    return result;
}

QStringList screenshotLikePatterns()
{
    return {u"%screen%shot%"_s, u"%bildschirmfoto%"_s, u"%capture d%cran%"_s, u"%captura de pantalla%"_s,
            u"%schermafbeelding%"_s};
}

} // namespace Cleanup

namespace Duplicates {

std::vector<Group> groups(const std::vector<MediaItem> &items)
{
    QHash<QString, std::vector<const MediaItem *>> buckets;
    for (const auto &item : items) {
        if (item.size <= 0 || !item.capturedAt || !item.width || !item.height)
            continue;
        const QString key = u"%1-%2-%3x%4"_s.arg(item.size).arg(qint64(*item.capturedAt)).arg(*item.width).arg(*item.height);
        buckets[key].push_back(&item);
    }
    std::vector<Group> result;
    for (auto it = buckets.begin(); it != buckets.end(); ++it) {
        auto members = it.value();
        if (members.size() < 2)
            continue;
        std::sort(members.begin(), members.end(), [](const MediaItem *a, const MediaItem *b) { return a->path < b->path; });
        Group group;
        group.id = it.key();
        for (size_t i = 0; i < members.size(); ++i) {
            group.items.append(members[i]->fileId);
            if (i > 0)
                group.wastedBytes += members[i]->size;
        }
        result.push_back(std::move(group));
    }
    std::sort(result.begin(), result.end(), [](const Group &a, const Group &b) {
        return a.wastedBytes != b.wastedBytes ? a.wastedBytes > b.wastedBytes : a.id < b.id;
    });
    return result;
}

std::optional<Keeper> keeper(const std::vector<MediaItem> &copies)
{
    if (copies.empty())
        return std::nullopt;
    const auto byPath = [](const MediaItem &a, const MediaItem &b) { return a.path < b.path; };
    const MediaItem &first = *std::min_element(copies.begin(), copies.end(), byPath);
    std::vector<MediaItem> favorites;
    for (const auto &copy : copies) {
        if (copy.isFavorite)
            favorites.push_back(copy);
    }
    if (favorites.size() == 1 && copies.size() > 1)
        return Keeper{favorites[0].fileId, KeepReason::Favorite};
    const std::vector<MediaItem> &pool = favorites.empty() ? copies : favorites;
    std::vector<MediaItem> own;
    for (const auto &copy : pool) {
        if (copy.isOwnStorage() && copy.permissions.canDelete())
            own.push_back(copy);
    }
    if (own.size() == 1 && pool.size() > 1)
        return Keeper{own[0].fileId, KeepReason::OwnFile};
    std::vector<MediaItem> candidates = own.empty() ? pool : own;
    std::sort(candidates.begin(), candidates.end(), byPath);
    std::vector<double> dates;
    for (const auto &candidate : candidates)
        dates.push_back(candidate.uploadedAt.value_or(candidate.modifiedAt));
    const auto oldest = std::min_element(dates.begin(), dates.end());
    if (oldest != dates.end() && std::count(dates.begin(), dates.end(), *oldest) == 1)
        return Keeper{candidates[size_t(oldest - dates.begin())].fileId, KeepReason::Oldest};
    return Keeper{candidates.empty() ? first.fileId : candidates.front().fileId, KeepReason::FirstByPath};
}

} // namespace Duplicates

qint64 cleanUpBytes(const QList<std::pair<FileId, qint64>> &files)
{
    QSet<FileId> seen;
    qint64 total = 0;
    for (const auto &[id, size] : files) {
        if (!seen.contains(id)) {
            seen.insert(id);
            total += size;
        }
    }
    return total;
}

} // namespace ncp::domain
