# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later

# win-shell: Explorer's "Upload to Nextcloud Photos" as an IExplorerCommand (SPEC-2026-11-27 §8.4), a COM in-process server
# without Qt. The MSIX declares it (AppxManifest.xml.in); the release workflow puts the DLL next to the app.
add_library(NextcloudPhotosShell SHARED NextcloudPhotosShell.cpp NextcloudPhotosShell.def ShellCommandLine.h)
target_link_libraries(NextcloudPhotosShell PRIVATE ncp_settings shlwapi ole32 shell32)
set_target_properties(NextcloudPhotosShell PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF PREFIX "")
