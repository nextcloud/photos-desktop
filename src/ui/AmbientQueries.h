// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the ambient features (SPEC-2026-11-27 §8.8, Apple §16.8) share in the UI: the photo of the day's 60-day history
// (in QSettings) and its caption. The index queries are `store::Ambient` (named here too, for the view models).

#pragma once

#include "domain/PhotoOfDay.h"
#include "model/Model.h"
#include "store/AmbientStore.h"

#include <QSet>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::ui::AmbientQueries {

/// A read-only connection to the account database for the calling thread.
store::AccountStore &reader(const QString &databasePath);

// The queries themselves are the store's (`store::Ambient`).
using store::Ambient::DailyPhoto;
using store::Ambient::Photo;
using store::Ambient::photoOfDay;
using store::Ambient::photos;

/// The 60-day history of photos of the day (per account, in QSettings), without `today`'s entry (so the choice of a
/// day stays the same however often it is computed).
QSet<FileId> recentlyShown(const QString &accountId, qint64 today);
/// Records the choice of `today` and drops entries older than the repeat window.
void remember(const QString &accountId, qint64 today, FileId fileId);

/// The caption: "On this day 3 years ago · Lisbon", "This week 2 years ago", "From your favourites · June 2019".
QString caption(const domain::PhotoOfDayChoice &choice);

} // namespace ncp::ui::AmbientQueries
