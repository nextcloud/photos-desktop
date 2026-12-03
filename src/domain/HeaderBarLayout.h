// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The window buttons of a GNOME header bar (SPEC §6.3, client-side decorations): which of close, minimise and maximise
// the desktop wants, and on which side, from GNOME's `org.gnome.desktop.wm.preferences button-layout` setting
// ("appmenu:minimize,maximize,close"). No I/O, no GUI.

#pragma once

#include <QString>
#include <QStringList>

namespace ncp::domain {

struct HeaderBarButtons
{
    /// Buttons at the start (left) of the window, in order: "close", "minimize", "maximize".
    QStringList start;
    /// Buttons at the end (right) of the window, in order.
    QStringList end;

    bool operator==(const HeaderBarButtons &) const = default;
};

/// GNOME's default: only a close button, at the end.
inline constexpr auto defaultButtonLayout = "appmenu:close";

/// Parses a button layout as GNOME writes it. Accepts the bare value ("icon:minimize,close") and the quoted form that
/// `gsettings get` prints ("'icon:minimize,close'"). Entries other than the three window buttons (appmenu, icon, menu,
/// spacer) and repeated buttons are dropped; without a colon every button is at the start. An empty or blank value
/// gives GNOME's default.
HeaderBarButtons parseButtonLayout(QString layout);

} // namespace ncp::domain
