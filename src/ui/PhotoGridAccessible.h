// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: the photo grid for screen readers (SPEC §6.5, §11): the grid is a list, every tile on screen an item of
// it ("Photo, 25 November 2026, favourite, 3 of 120"), selectable and focusable, with Open (press) and Focus actions.
// The tiles are drawn as scene-graph nodes, not items, so they get `QAccessibleInterface`s of their own, made for the
// tiles in view and dropped when they scroll away. Narrator/NVDA (UI Automation, IAccessible2 through Qt's bridge),
// Orca (AT-SPI) and VoiceOver read the same tree.

#pragma once

#include <QAccessible>

namespace ncp::ui {

class PhotoGrid;

namespace PhotoGridAccessible {
/// Installs the accessibility factory for PhotoGrid (once per process).
void install();
/// Tells assistive technology that the current tile changed (call when the grid has focus).
void notifyCurrentChanged(PhotoGrid *grid);
/// The spoken name of the tile at `index` (tests, the audit).
QString tileName(PhotoGrid *grid, int index);
} // namespace PhotoGridAccessible

} // namespace ncp::ui
