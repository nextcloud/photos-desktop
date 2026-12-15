// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The reader connections of an account database (SPEC §4.3): one read-only connection per thread and database file,
// opened on first use and closed with the thread. Worker threads of the view models and services read through it.

#pragma once

#include "AccountStore.h"

namespace ncp::store {

/// The calling thread's read-only connection to the account database at `databasePath`.
AccountStore &threadReader(const QString &databasePath);

} // namespace ncp::store
