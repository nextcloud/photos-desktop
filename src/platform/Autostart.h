// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Start at login (SPEC §8.3), minimised to the tray (`--minimized`): the Windows Run key (per-user installs; MSIX's
// StartupTask is a follow-up), an XDG autostart file on Linux (the Background portal inside Flatpak is a follow-up),
// a LaunchAgent on the Mac (development builds only; off by default).

#pragma once

#include <QString>

namespace ncp::platform::Autostart {

bool isEnabled();
/// Writes or removes the entry; false when that failed.
bool setEnabled(bool on);
/// Where the entry lives (for the log and the settings page).
QString location();
/// The command line the entry starts.
QString command();

} // namespace ncp::platform::Autostart
