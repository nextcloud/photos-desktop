// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: the Windows share sheet's "Nextcloud Photos" (SPEC-2026-11-27 §8.4). The MSIX declares a share target for
// photos and videos (`windows.shareTarget`, AppxManifest.xml.in); Windows then starts the app with a share-target
// activation instead of arguments. The files of that share are read here, before the single-instance hand-over, and
// take the same path as `--upload FILES…` (the Upload dialog of CaptureUploadRouter). Items without a file-system path
// (shared from other apps) are copied into the app's cache first. Windows with package identity only; elsewhere
// nothing.

#pragma once

#include <QString>
#include <QStringList>

namespace ncp::platform::ShellShareTarget {

/// The files of a share-target activation (empty when the app was started otherwise). Blocks until Windows has
/// handed them over; reports the share as completed. `copyFolder` receives copies of items without a path.
QStringList takeSharedFiles(const QString &copyFolder);

} // namespace ncp::platform::ShellShareTarget
