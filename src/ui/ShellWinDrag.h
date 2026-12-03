// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: photos dragged out as virtual files on Windows (SPEC §6.4). A converter on Qt's own OLE data object
// (QWindowsMimeConverter) turns the drag's `application/x-nextcloud-photos-virtual-files` marker into the shell's
// `FileGroupDescriptorW` (names, sizes, times; built by domain/ShellDragOut) and `FileContents` (one stream per file,
// `lindex` = the file). Explorer asks for each file's contents only when the photos are dropped; the converter then
// has PhotoDrag download it (or opens the local copy) and hands Explorer a stream on the file. Windows only.

#pragma once

namespace ncp::ui::ShellWinDrag {

/// Registers the converter with Qt once (after the QGuiApplication exists).
void ensureRegistered();

} // namespace ncp::ui::ShellWinDrag
