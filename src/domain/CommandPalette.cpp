// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/CommandPalette.swift.

#include "CommandPalette.h"

#include "FuzzyMatch.h"

#include <QCollator>
#include <QHash>
#include <QSet>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain::CommandPalette {

std::optional<Intent> intent(const QString &query)
{
    const QString typed = query.trimmed();
    if (!typed.isEmpty() && typed.size() <= 5 && std::all_of(typed.begin(), typed.end(), [](QChar c) { return c == QChar(0x2605); }))
        return Intent{Intent::Type::Rate, {}, int(typed.size())};
    const QStringList words = FuzzyMatch::words(query);
    if (words.isEmpty())
        return std::nullopt;
    const QString &first = words.first();
    QStringList rest;
    const bool joined = words.size() > 1 && (words[1] == u"to" || words[1] == u"into");
    if (first == u"add" && joined) {
        rest = words.mid(2);
    } else if ((first == u"put" || first == u"move" || first == u"copy") && words.size() > 1 &&
               (words[1] == u"in" || words[1] == u"into" || words[1] == u"to")) {
        rest = words.mid(2);
    } else if (first == u"add" && words.size() > 1 && !joined) {
        // "add summer".
        rest = words.mid(1);
    }
    const QStringList album = !rest.isEmpty() && rest.first() == u"album" ? rest.mid(1) : rest;
    if (!album.isEmpty())
        return Intent{Intent::Type::AddToAlbum, album.join(u' '), 0};
    bool ok = false;
    if (first == u"rate" && words.size() > 1) {
        const int stars = words[1].toInt(&ok);
        if (ok && stars >= 0 && stars <= 5)
            return Intent{Intent::Type::Rate, {}, stars};
    }
    if (words.size() == 2 && (words[1] == u"star" || words[1] == u"stars")) {
        const int stars = words[0].toInt(&ok);
        if (ok && stars >= 0 && stars <= 5)
            return Intent{Intent::Type::Rate, {}, stars};
    }
    return std::nullopt;
}

Item searchItem(const QList<SearchFilter> &filters, const QString &title)
{
    QStringList ids, labels;
    for (const auto &filter : filters) {
        ids.append(filter.id());
        labels.append(filter.label());
    }
    Item item;
    item.id = u"search:"_s + ids.join(u'|');
    item.title = title.isEmpty() ? labels.join(u" · "_s) : title;
    item.icon = u"search"_s;
    item.kind = Kind::Search;
    item.action = QJsonObject{{u"type"_s, u"search"_s}, {u"filters"_s, SearchFilter::toJson(filters)}};
    return item;
}

QList<Item> rank(const QString &query, const QList<Item> &items, const QStringList &recents, bool hasSelection,
                 const std::optional<NaturalSearch::Interpretation> &interpretation, const QList<Item> &extra)
{
    QList<Item> usable;
    for (const auto &item : items + extra) {
        if (hasSelection || !item.needsSelection)
            usable.append(item);
    }
    const QStringList typed = FuzzyMatch::words(query);
    if (typed.isEmpty()) {
        QHash<QString, Item> byId;
        for (const auto &item : usable) {
            if (!byId.contains(item.id))
                byId.insert(item.id, item);
        }
        QList<Item> result;
        QSet<QString> seen;
        for (const auto &id : recents) {
            if (byId.contains(id) && !seen.contains(id)) {
                result.append(byId.value(id));
                seen.insert(id);
            }
        }
        // Then: what acts on the selection, then the main places.
        for (const auto &item : usable) {
            if (hasSelection && item.needsSelection && item.kind == Kind::Command && !seen.contains(item.id)) {
                result.append(item);
                seen.insert(item.id);
            }
        }
        for (const auto &item : usable) {
            if (item.kind == Kind::Destination && !seen.contains(item.id)) {
                result.append(item);
                seen.insert(item.id);
            }
        }
        return result.mid(0, limit);
    }
    QSet<QString> extraIds;
    for (const auto &item : extra)
        extraIds.insert(item.id);
    struct Scored
    {
        Item item;
        double score;
    };
    QList<Scored> scored;
    for (const auto &item : usable) {
        auto score = FuzzyMatch::scoreWords(typed, item.title, item.keywords);
        if (!score)
            continue;
        const auto position = recents.indexOf(item.id);
        if (position >= 0)
            *score += 0.12 * (1.0 - double(position) / double(std::max<qsizetype>(recentLimit, recents.size())));
        // Commands on a selection come first while there is one; entries made for the typed words are what was asked for.
        if (hasSelection && item.needsSelection)
            *score += 0.04;
        if (extraIds.contains(item.id))
            *score += 0.3;
        scored.append({item, *score});
    }
    if (interpretation) {
        int structured = 0;
        for (const auto &filter : interpretation->filters)
            structured += filter.isStructured() ? 1 : 0;
        if (structured >= 2 || (interpretation->isStructured() && interpretation->text())) {
            // Several chips: what the words say as a whole beats every single name, unless a name is exactly what was
            // typed ("Lisbon 2025" the album): then the search comes right after it.
            double best = 0;
            for (const auto &s : scored)
                best = std::max(best, s.score);
            scored.append({searchItem(interpretation->filters), best >= exactScore ? best - 0.01 : std::max(best, 1.0) + 0.2});
        }
    }
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(scored.begin(), scored.end(), [&](const Scored &a, const Scored &b) {
        if (a.score != b.score)
            return a.score > b.score;
        if (a.item.kind != b.item.kind)
            return int(a.item.kind) < int(b.item.kind);
        return collator.compare(a.item.title, b.item.title) < 0;
    });
    QList<Item> result;
    QSet<QString> seen;
    for (const auto &s : scored) {
        if (seen.contains(s.item.id))
            continue;
        seen.insert(s.item.id);
        result.append(s.item);
        if (result.size() >= limit)
            break;
    }
    return result;
}

QStringList remembering(const QString &id, const QStringList &recents)
{
    QStringList result{id};
    for (const auto &other : recents) {
        if (other != id)
            result.append(other);
    }
    return result.mid(0, recentLimit);
}

} // namespace ncp::domain::CommandPalette
