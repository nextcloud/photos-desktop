// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The command palette (Ctrl+K / ⌘K, SPEC §6.2, Apple §16.2, Apple §16.2): one field that goes anywhere and does
// anything — destinations, albums, places, smart albums, years, commands, and searches typed in words ("Lisbon 2019").
// This is the part without UI: what an entry is, what typed words ask for, and the order of the entries.
// Ported from photos-apple: PhotosDomain/CommandPalette.swift.

#pragma once

#include "NaturalSearch.h"
#include "SearchFilter.h"

#include <QJsonObject>

namespace ncp::domain::CommandPalette {

/// What kind of thing an entry is; the list says it at the end of the row. Ties sort in this order.
enum class Kind { Search, Command, Destination, Album, Person, Place, Tag, Year, Settings };

struct Item
{
    /// Stable across launches (recent entries are remembered by it).
    QString id;
    QString title;
    QString subtitle;
    QString icon;
    /// Other words it is found by ("upload" for "Import…", "trash" for Recently deleted).
    QStringList keywords;
    Kind kind = Kind::Command;
    /// Acts on the selected photos (only offered while there is a selection).
    bool needsSelection = false;
    /// What choosing it does: {"type": "go"|"album"|"place"|"search"|"command"|"addToAlbum"|"rate"|…, …}.
    QJsonObject action;
};

/// What the words ask for beyond a name.
struct Intent
{
    enum class Type { AddToAlbum, Rate };
    Type type = Type::AddToAlbum;
    QString album;
    int stars = 0;
    bool operator==(const Intent &) const = default;
};

std::optional<Intent> intent(const QString &query);

/// How many entries the list shows at most.
constexpr int limit = 40;
/// How many recent entries are remembered.
constexpr int recentLimit = 8;
/// The score of a name typed in full.
constexpr double exactScore = 1.05;

/// The entries for `query`, best first. Nothing typed: recent entries, then the selection's commands, then the
/// destinations. With an interpretation of two or more chips, its search is the first entry (unless a name was typed
/// exactly). `extra` are entries made for the typed words (albums to add to), ranked higher.
QList<Item> rank(const QString &query, const QList<Item> &items, const QStringList &recents, bool hasSelection,
                 const std::optional<NaturalSearch::Interpretation> &interpretation = std::nullopt,
                 const QList<Item> &extra = {});

/// The entry that searches for chips. Its title is the chips' labels ("Lisbon · 2019") unless one is given.
Item searchItem(const QList<SearchFilter> &filters, const QString &title = {});

/// `recents` with `id` on top, at most `recentLimit`.
QStringList remembering(const QString &id, const QStringList &recents);

} // namespace ncp::domain::CommandPalette
