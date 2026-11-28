// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// create-finish: the smart albums of the `smartAlbum` table as the shared list sees them (SPEC §16.4): the rows with
// their rule (a saved search's chips as their rule), and the changes a merge with the server brings. Also migration
// 10: the camera's make and model in Insights' EXIF facts, which smart album rules match as the Apple app does.

#pragma once

#include "AccountStore.h"
#include "domain/SmartAlbumList.h"

namespace ncp::store::SmartAlbums {

/// Migration 10: `insightsExif.make` and `.model`; photos with camera facts are read again to fill them.
void migrate10(Database &db);

/// Every smart album of this device, with its rule as `SmartRule` JSON.
std::vector<domain::SmartAlbumRow> rows(Database &db);
/// Adds, updates and removes smart albums as a merge says.
void apply(Database &db, const domain::SmartAlbumSyncing::Changes &changes);

} // namespace ncp::store::SmartAlbums
