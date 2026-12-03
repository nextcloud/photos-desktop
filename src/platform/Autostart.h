// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Start at login (SPEC §4.4), minimised to the tray (`--minimized`): the Windows Run key (per-user installs; MSIX's
// StartupTask is a follow-up), an XDG autostart file on Linux, a LaunchAgent on the Mac (development builds only; off
// by default). AppImage: the entry starts the image ($APPIMAGE), not the executable in its temporary mount. Flatpak
// (FLATPAK_ID set): the sandbox cannot write the host's autostart folder, so the XDG Background portal's
// RequestBackground (autostart, commandline) makes the entry; whether it was asked for is remembered in the settings.

#pragma once

#include <QString>
#include <QStringList>

namespace ncp::platform::Autostart {

bool isEnabled();
/// Writes or removes the entry; false when that failed.
bool setEnabled(bool on);
/// Where the entry lives (for the log and the settings page).
QString location();
/// The command line the entry starts.
QString command();

/// The Exec line that starts `program` minimised (desktop-entry quoting; with `env NCP_PROFILE=…` for a profile).
QString execLine(const QString &program, const QString &profile);
/// The command line inside the Flatpak sandbox that the Background portal starts at login.
QStringList portalCommandLine(const QString &profile);

} // namespace ncp::platform::Autostart
