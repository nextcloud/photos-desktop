// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/FamilySuggestions.swift.

#include "FamilySuggestions.h"

#include "Cleanup.h"

#include <QCollator>
#include <QHash>
#include <QMap>

#include <algorithm>

namespace ncp::domain {

FamilyFolderMoment FamilyFolderMoment::of(const MediaItem &item)
{
    FamilyFolderMoment moment;
    moment.timestamp = item.timestamp();
    if (item.latitude && item.longitude) {
        const GeoCoordinate coordinate{*item.latitude, *item.longitude};
        if (coordinate.isValid())
            moment.coordinate = coordinate;
    }
    moment.place = item.place;
    return moment;
}

QString FamilySuggestion::id() const
{
    return (reason == Reason::People ? QStringLiteral("people-") : QStringLiteral("day-")) + QString::number(date.toSecsSinceEpoch());
}

namespace FamilySuggestions {

std::optional<SharedPlace> sharedPlace(const MediaItem &item, const std::vector<FamilyFolderMoment> &moments)
{
    const auto own = FamilyFolderMoment::of(item);
    for (const auto &moment : moments) {
        if (own.coordinate && moment.coordinate && own.coordinate->distance(*moment.coordinate) <= sameEventDistance)
            return SharedPlace{own.place.isEmpty() ? moment.place : own.place};
        if (!own.place.isEmpty() && !moment.place.isEmpty() && own.place.compare(moment.place, Qt::CaseInsensitive) == 0)
            return SharedPlace{own.place};
    }
    return std::nullopt;
}

namespace {

/// Newest first, in parts of at most `maximumPerSuggestion`.
QList<QList<qint64>> split(std::vector<MediaItem> items)
{
    std::sort(items.begin(), items.end(), [](const MediaItem &a, const MediaItem &b) {
        return a.timestamp() != b.timestamp() ? a.timestamp() > b.timestamp() : a.fileId > b.fileId;
    });
    QList<QList<qint64>> parts;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i % maximumPerSuggestion == 0)
            parts.append(QList<qint64>{});
        parts.last().append(items[i].fileId);
    }
    return parts;
}

} // namespace

std::vector<FamilySuggestion> suggestions(const std::vector<FamilyCandidate> &candidates, const QSet<QString> &members,
                                          const std::vector<FamilyFolderMoment> &folder, const QSet<qint64> &decided,
                                          const CalendarContext &calendar)
{
    QMap<qint64, std::vector<FamilyFolderMoment>> days;
    for (const auto &moment : folder)
        days[calendar.startOfDay(calendar.fromSeconds(moment.timestamp)).toSecsSinceEpoch()].push_back(moment);
    QMap<qint64, std::vector<MediaItem>> byDay;
    QHash<qint64, QString> placeOfDay;
    struct Month
    {
        std::vector<MediaItem> items;
        QSet<QString> names;
    };
    QMap<qint64, Month> byMonth;
    for (const auto &[item, people] : candidates) {
        if (decided.contains(item.fileId) || item.isLivePhotoVideo || item.isArchived || Cleanup::isScreenshot(item) ||
            Cleanup::isScreenRecording(item))
            continue;
        const QDateTime moment = calendar.fromSeconds(item.timestamp());
        const qint64 day = calendar.startOfDay(moment).toSecsSinceEpoch();
        const auto moments = days.constFind(day);
        if (moments != days.constEnd()) {
            if (const auto match = sharedPlace(item, *moments)) {
                byDay[day].push_back(item);
                if (!match->name.isEmpty())
                    placeOfDay[day] = match->name;
                continue;
            }
        }
        QSet<QString> present = people;
        present.intersect(members);
        if (present.isEmpty())
            continue;
        const QDate date = moment.date();
        const auto start = calendar.date(date.year(), date.month(), 1);
        const qint64 month = start ? start->toSecsSinceEpoch() : day;
        byMonth[month].items.push_back(item);
        byMonth[month].names.unite(present);
    }
    std::vector<FamilySuggestion> result;
    for (auto it = byDay.cbegin(); it != byDay.cend(); ++it) {
        for (const auto &part : split(it.value())) {
            FamilySuggestion suggestion;
            suggestion.reason = FamilySuggestion::Reason::SharedDay;
            suggestion.date = QDateTime::fromSecsSinceEpoch(it.key(), calendar.zone);
            suggestion.place = placeOfDay.value(it.key());
            suggestion.fileIds = part;
            result.push_back(suggestion);
        }
    }
    QCollator collator(calendar.locale);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    for (auto it = byMonth.cbegin(); it != byMonth.cend(); ++it) {
        QStringList names(it->names.cbegin(), it->names.cend());
        std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
        for (const auto &part : split(it->items)) {
            FamilySuggestion suggestion;
            suggestion.reason = FamilySuggestion::Reason::People;
            suggestion.date = QDateTime::fromSecsSinceEpoch(it.key(), calendar.zone);
            suggestion.names = names;
            suggestion.fileIds = part;
            result.push_back(suggestion);
        }
    }
    std::stable_sort(result.begin(), result.end(), [](const FamilySuggestion &a, const FamilySuggestion &b) {
        if (a.date != b.date)
            return a.date > b.date;
        return a.fileIds.size() > b.fileIds.size();
    });
    return result;
}

} // namespace FamilySuggestions

} // namespace ncp::domain
