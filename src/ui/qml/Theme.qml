// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Design tokens per platform (SPEC §6.3): metrics, colours and icons follow Windows 11, KDE Plasma, GNOME or macOS.

pragma Singleton

import QtQuick
import Nextcloud.Photos.Core

QtObject {
    id: theme

    readonly property string desktop: App.desktop
    readonly property bool isWindows: desktop === "windows"
    readonly property bool isMac: desktop === "macos"
    readonly property bool isKde: desktop === "kde"
    readonly property bool isGnome: desktop === "gnome"
    /// KDE and the Mac have a menu bar; Windows 11 apps and GNOME apps do not.
    readonly property bool usesMenuBar: isMac || isKde
    /// GNOME's header bar puts the title in the middle.
    readonly property bool centeredTitle: isGnome
    readonly property bool hasFluentFont: isWindows && Qt.fontFamilies().indexOf("Segoe Fluent Icons") >= 0

    readonly property SystemPalette palette: SystemPalette { colorGroup: SystemPalette.Active }
    readonly property SystemPalette disabledPalette: SystemPalette { colorGroup: SystemPalette.Disabled }
    readonly property bool dark: Qt.styleHints.colorScheme === Qt.ColorScheme.Dark

    /// Nextcloud blue (SPEC §2), a little lighter on dark backgrounds.
    readonly property color accent: dark ? "#3aa8e8" : "#0082c9"
    /// d8-quality: the accent as a fill behind white text or symbols (selected rows, badges): 5:1 against white in both
    /// modes (the lighter `accent` is for text and icons on the window's background; white on it is 2.6:1 in dark mode).
    readonly property color accentFill: dark ? "#1a73b8" : "#0071b0"
    /// d8-quality: the accent for text on the window's background: Nextcloud blue is 4.2:1 on white, this 5.9:1.
    readonly property color accentText: dark ? accent : "#00679e"
    /// White text and symbols on `accentFill`.
    readonly property color textOnAccent: "#ffffff"

    // Meaning colours, per look and scheme. The first of each pair is for text, icons and marks on the window's own
    // backgrounds (4.5:1 or more against the look's window, content and sidebar colours, light and dark); the `…Fill`
    // is a fill behind white text or symbols (`textOnDanger`; 4.5:1 or more against white).
    /// Errors, failures, destructive things. Fluent's critical red on Windows, Adwaita's destructive red on GNOME (and
    /// on the Mac), Breeze's negative red on KDE; text takes the darker step of each where the fill is too light.
    readonly property color danger: isWindows ? (dark ? "#ff99a4" : "#c42b1c")
                                   : isKde ? (dark ? "#ed8089" : "#bf0303")
                                   : isMac ? (dark ? "#ff6961" : "#c01c28")
                                   : (dark ? "#ff7b63" : "#c01c28")
    readonly property color dangerFill: isWindows ? "#c42b1c"
                                       : isKde ? "#c0392b"
                                       : isMac ? "#e01b24"
                                       : (dark ? "#c01c28" : "#e01b24")
    readonly property color textOnDanger: "#ffffff"
    /// Done, up to date, available.
    readonly property color success: isWindows ? (dark ? "#6ccb5f" : "#0f7b0f") : (dark ? "#57e389" : "#18794a")
    /// Something needs a look but nothing failed.
    readonly property color warning: isWindows ? (dark ? "#fce100" : "#9d5d00") : (dark ? "#ffc252" : "#905300")

    // Over photos and other media (the same in every look and scheme: the picture is the background).
    /// The translucent black over photos and behind what is laid over them (the crop's outside, labels on tiles).
    readonly property color scrim: Qt.rgba(0, 0, 0, 0.6)
    /// A lighter and a darker step: a hint of shade (hover, the top of a caption's gradient) and the foot of a caption.
    readonly property color scrimSoft: Qt.rgba(0, 0, 0, 0.45)
    readonly property color scrimStrong: Qt.rgba(0, 0, 0, 0.75)
    /// The pill behind a badge on a tile (duration, marks, "not backed up").
    readonly property color badgeBackground: Qt.rgba(0, 0, 0, 0.55)
    /// Text and symbols over a scrim, a badge or a dark stage; the dimmer steps for what matters less.
    readonly property color overlayText: "#ffffff"
    readonly property color overlayTextSecondary: Qt.rgba(1, 1, 1, 0.8)
    readonly property color overlayTextTertiary: Qt.rgba(1, 1, 1, 0.7)
    /// The soft shadow under text that lies on a picture without a scrim (the photo frame's clock).
    readonly property color overlayTextShadow: Qt.rgba(0, 0, 0, 0.35)
    /// Rating stars over a picture or a dark stage, and on the window's background.
    readonly property color overlayStar: "#ffcc00"
    readonly property color star: dark ? "#f6d32d" : "#e5a50a"
    /// The dark stage behind a photo that is looked at closely (culling, comparing).
    readonly property color stageBackground: "#161616"
    /// A message that floats over the page (the banner, "Preparing…"): dark in both schemes, with `overlayText`.
    readonly property color toastBackground: dark ? "#3a3a3c" : "#2c2c2e"
    /// The action's label on a toast (a light accent: 8:1 on the toast).
    readonly property color toastAction: "#8fd0ff"
    /// A card that groups facts on a page (Insights, Clean Up): Fluent's card fill on Windows, a hint of shade elsewhere.
    readonly property color cardBackground: isWindows ? (dark ? "#2d2d2d" : "#ffffff") : placeholder
    /// Behind map tiles while they load.
    readonly property color mapBackground: dark ? "#1f2326" : "#e9eef2"

    readonly property color text: palette.windowText
    readonly property color secondaryText: Qt.rgba(text.r, text.g, text.b, 0.62)
    // d8-quality: 0.55 (was 0.42) so that text in it keeps 4.5:1 in light mode too (it was 3:1).
    readonly property color tertiaryText: Qt.rgba(text.r, text.g, text.b, 0.55)
    readonly property color separator: Qt.rgba(text.r, text.g, text.b, isGnome ? 0.12 : 0.10)
    readonly property color placeholder: Qt.rgba(text.r, text.g, text.b, 0.07)
    readonly property color sidebarBackground: isGnome ? (dark ? "#2e2e32" : "#ebebed")
                                              : isMac ? (dark ? "#2a2a2c" : "#e8e8ea")
                                              : isWindows ? (dark ? "#202020" : "#f3f3f3")
                                              : palette.window
    /// linux-polish: libadwaita's header bar colour (the content pane's header bar on GNOME).
    readonly property color headerBarBackground: isGnome ? (dark ? "#2e2e32" : "#ffffff") : contentBackground
    readonly property color contentBackground: isWindows ? (dark ? "#272727" : "#f9f9f9")
                                              : isGnome ? palette.base
                                              : palette.base
    readonly property color selectionFill: isWindows ? Qt.rgba(text.r, text.g, text.b, 0.06)
                                          : isGnome ? Qt.rgba(text.r, text.g, text.b, 0.10)
                                          : isMac ? Qt.rgba(text.r, text.g, text.b, 0.10)
                                          : Qt.rgba(accent.r, accent.g, accent.b, 0.20)

    readonly property real radius: isWindows ? 4 : isGnome ? 8 : isMac ? 6 : 3
    readonly property real cardRadius: isWindows ? 8 : isGnome ? 12 : isMac ? 10 : 4
    readonly property real sidebarWidth: isWindows ? 280 : isGnome ? 250 : 230
    readonly property real sidebarRowHeight: isWindows ? 36 : isGnome ? 38 : isMac ? 28 : 32
    readonly property real headerHeight: isWindows ? 56 : isGnome ? 47 : isMac ? 52 : 44
    readonly property real gridSpacing: 2
    readonly property real gridHeaderHeight: isWindows ? 48 : 44
    // The scale for spacing, margins and padding. Its steps are the values the layouts were written with (4, 6, 8,
    // 10, 12, 16) in the Windows, KDE and Mac looks; GNOME is airier from `spacingM` up, as libadwaita is (`spacing`
    // was 12 there from the start). Smaller distances (0–3) and one-off layout constants stay numbers.
    readonly property real spacingXs: 4
    readonly property real spacingS: 6
    readonly property real spacingM: isGnome ? 12 : 8
    readonly property real spacingL: isGnome ? 14 : 10
    readonly property real spacingXl: isGnome ? 16 : 12
    readonly property real spacingXxl: isGnome ? 18 : 16
    /// The usual distance between things that belong together (`spacingM`).
    readonly property real spacing: spacingM
    /// The corners of a small label over a picture or of a key cap (the same in every look).
    readonly property real badgeRadius: 4
    readonly property real margin: isWindows ? 24 : isGnome ? 18 : 16

    // Text scaling (SPEC §9.1): the system's text size reaches the app as its default font (Windows "Text size", the
    // Linux font size and DPI). `textScale` is that font against the platform's own default, so a size written in
    // pixels grows with it: `fontSize(22)` is 22 at 100 %. (Within 4 % it counts as 100 %: font rounding.)
    readonly property real baseFontPixelSize: Qt.platform.os === "windows" ? 12 : Qt.platform.os === "linux" ? (isKde ? 13 : 15) : 13
    readonly property real textScale: {
        const scale = Application.font.pixelSize > 0 ? Application.font.pixelSize / baseFontPixelSize : 1
        return Math.abs(scale - 1) < 0.04 ? 1 : scale
    }
    /// A font size given in pixels at 100 % text size.
    function fontSize(pixels) { return Math.round(pixels * textScale) }

    readonly property font titleFont: Qt.font({
        family: Application.font.family,
        pixelSize: fontSize(isWindows ? 20 : isGnome ? 15 : isMac ? 15 : 17),
        weight: isGnome || isMac ? Font.Bold : Font.DemiBold
    })
    readonly property font headingFont: Qt.font({
        family: Application.font.family,
        pixelSize: fontSize(isWindows ? 28 : 24),
        weight: Font.DemiBold
    })
    readonly property font sectionFont: Qt.font({
        family: Application.font.family,
        pixelSize: Math.round(Application.font.pixelSize * 1.15),
        weight: Font.DemiBold
    })
    readonly property font smallFont: Qt.font({
        family: Application.font.family,
        pixelSize: Math.max(10, Math.round(Application.font.pixelSize * 0.88))
    })
    readonly property font captionFont: Qt.font({
        family: Application.font.family,
        pixelSize: Math.max(10, Math.round(Application.font.pixelSize * 0.8)),
        weight: Font.DemiBold,
        capitalization: isWindows || isGnome ? Font.MixedCase : Font.AllUppercase
    })

    // Icons: Segoe Fluent Icons on Windows, the icon theme (Breeze, Adwaita) on Linux, the bundled set elsewhere.
    readonly property var icons: ({
        "library": { win: 0xE91B, gnome: "image-x-generic-symbolic", kde: "view-preview" },
        // A heart everywhere, like the badge on the tiles (PhotoGrid draws a heart); Adwaita and Breeze only have stars.
        "favorite": { win: 0xEB51, gnome: "", kde: "" },
        "favorite-filled": { win: 0xEB52, gnome: "", kde: "" },
        "recent": { win: 0xE8B5, gnome: "", kde: "" }, // Recently Added: a tray with an arrow into it
        "album": { win: 0xE7AA, gnome: "folder-pictures-symbolic", kde: "folder-pictures" },
        "shared": { win: 0xE716, gnome: "system-users-symbolic", kde: "system-users" },
        "place": { win: 0xE707, gnome: "mark-location-symbolic", kde: "mark-location" },
        "people": { win: 0xE77B, gnome: "avatar-default-symbolic", kde: "user-identity" },
        "memories": { win: 0xE81C, gnome: "document-open-recent-symbolic", kde: "view-calendar-day" },
        "folder": { win: 0xE8B7, gnome: "folder-symbolic", kde: "folder" },
        "tag": { win: 0xE8EC, gnome: "tag-symbolic", kde: "tag" },
        "archive": { win: 0xE7B8, gnome: "package-x-generic-symbolic", kde: "archive-insert" },
        "trash": { win: 0xE74D, gnome: "user-trash-symbolic", kde: "edit-delete" },
        "settings": { win: 0xE713, gnome: "emblem-system-symbolic", kde: "configure" },
        "search": { win: 0xE721, gnome: "system-search-symbolic", kde: "search" },
        "share": { win: 0xE72D, gnome: "send-to-symbolic", kde: "document-share" },
        "info": { win: 0xE946, gnome: "help-about-symbolic", kde: "documentinfo" },
        "download": { win: 0xE896, gnome: "folder-download-symbolic", kde: "download" },
        "upload": { win: 0xE898, gnome: "document-send-symbolic", kde: "cloud-upload" },
        "transfers": { win: 0xE753, gnome: "network-transmit-symbolic", kde: "folder-cloud" }, // the uploads (feat/qt-upload)
        "rotate": { win: 0xE7AD, gnome: "object-rotate-right-symbolic", kde: "object-rotate-right" },
        "play": { win: 0xE768, gnome: "media-playback-start-symbolic", kde: "media-playback-start" },
        "pause": { win: 0xE769, gnome: "media-playback-pause-symbolic", kde: "media-playback-pause" },
        "close": { win: 0xE711, gnome: "window-close-symbolic", kde: "window-close" },
        "back": { win: 0xE72B, gnome: "go-previous-symbolic", kde: "go-previous" },
        "forward": { win: 0xE72A, gnome: "go-next-symbolic", kde: "go-next" },
        "add": { win: 0xE710, gnome: "list-add-symbolic", kde: "list-add" },
        "more": { win: 0xE712, gnome: "view-more-symbolic", kde: "overflow-menu" },
        "menu": { win: 0xE700, gnome: "open-menu-symbolic", kde: "application-menu" },
        "edit": { win: 0xE70F, gnome: "document-edit-symbolic", kde: "document-edit" },
        "refresh": { win: 0xE72C, gnome: "view-refresh-symbolic", kde: "view-refresh" },
        // The bundled magnifiers on GNOME: Adwaita 50's zoom icons are a filled −/+ square that reads as collapse/expand.
        "zoom-in": { win: 0xE8A3, gnome: "", kde: "zoom-in" },
        "zoom-out": { win: 0xE71F, gnome: "", kde: "zoom-out" },
        "check": { win: 0xE73E, gnome: "object-select-symbolic", kde: "dialog-ok" },
        "select": { win: 0xE762, gnome: "selection-mode-symbolic", kde: "edit-select-all" },
        "video": { win: 0xE714, gnome: "video-x-generic-symbolic", kde: "video-symbolic" }, // linux-pass: Breeze mimetype icons are coloured
        "photo": { win: 0xEB9F, gnome: "camera-photo-symbolic", kde: "camera-photo" },
        "filter": { win: 0xE71C, gnome: "funnel-symbolic", kde: "view-filter" },
        "account": { win: 0xE77B, gnome: "avatar-default-symbolic", kde: "user" },
        "open-external": { win: 0xE8A7, gnome: "external-link-symbolic", kde: "internet-services" },
        "copy": { win: 0xE8C8, gnome: "edit-copy-symbolic", kde: "edit-copy" },
        "link": { win: 0xE71B, gnome: "insert-link-symbolic", kde: "link" },
        "slideshow": { win: 0xE786, gnome: "x-office-presentation-symbolic", kde: "view-presentation" },
        "live": { win: 0xE7F8, gnome: "camera-video-symbolic", kde: "media-playback-start" },
        "sync": { win: 0xE895, gnome: "view-refresh-symbolic", kde: "view-refresh" },
        "offline": { win: 0xF384, gnome: "network-offline-symbolic", kde: "network-disconnect" },
        // share-offline: kept on this computer (SPEC §7.19).
        "available-offline": { win: 0xEBD3, gnome: "folder-download-symbolic", kde: "cloud-download" },
        "grid": { win: 0xF0E2, gnome: "view-grid-symbolic", kde: "view-list-icons" },
        "map": { win: 0xE826, gnome: "map-symbolic", kde: "map-flat" },
        "sidebar": { win: 0xE700, gnome: "sidebar-show-symbolic", kde: "sidebar-show-symbolic" },
        "logout": { win: 0xF3B1, gnome: "system-log-out-symbolic", kde: "system-log-out" },
        "image-missing": { win: 0xE7BA, gnome: "image-missing-symbolic", kde: "image-missing" },
        // Backup and device import (D3)
        "device": { win: 0xE88E, gnome: "media-removable-symbolic", kde: "drive-removable-media" },
        // capture: upload dialog, folder browser, backup in the Library, free up space
        "folder-new": { win: 0xE8F4, gnome: "folder-new-symbolic", kde: "folder-new" },
        "not-backed-up": { win: 0xE753, gnome: "network-offline-symbolic", kde: "cloud-upload" },
        "free-up": { win: 0xEDA2, gnome: "drive-harddisk-symbolic", kde: "edit-clear-all" },
        // Editing (D5)
        "undo": { win: 0xE7A7, gnome: "edit-undo-symbolic", kde: "edit-undo" },
        "redo": { win: 0xE7A6, gnome: "edit-redo-symbolic", kde: "edit-redo" },
        "rotate-left": { win: 0xE80C, gnome: "object-rotate-left-symbolic", kde: "object-rotate-left" },
        "flip": { win: 0xE8AB, gnome: "object-flip-horizontal-symbolic", kde: "object-flip-horizontal" },
        "compare": { win: 0xE7B3, gnome: "view-dual-symbolic", kde: "view-split-left-right" },
        "auto": { win: 0xE945, gnome: "display-brightness-symbolic", kde: "tools-wizard" },
        // edit2: the editor's tools (Apple EditorView.Tool); GNOME draws the bundled ones.
        "tool-adjust": { win: 0xE9E9, gnome: "", kde: "adjustlevels" },
        "tool-crop": { win: 0xE7A8, gnome: "", kde: "transform-crop" },
        "tool-remove": { win: 0xE75C, gnome: "", kde: "draw-eraser" },
        "tool-presets": { win: 0xE81E, gnome: "", kde: "bookmarks" },
        "tool-filters": { win: 0xE71C, gnome: "", kde: "color-mode-black-white" }, // linux-pass: color-management is coloured
        "tool-curves": { win: 0xE9D9, gnome: "", kde: "adjustcurves" },
        "tool-color": { win: 0xE790, gnome: "", kde: "color-picker" },
        "tool-masks": { win: 0xE77B, gnome: "", kde: "path-mask-edit" },
        "tool-raw": { win: 0xE722, gnome: "", kde: "camera-photo" },
        // core-finish: Recently deleted, Clean up, date and location
        "restore": { win: 0xE777, gnome: "edit-undo-symbolic", kde: "edit-undo" },
        "cleanup": { win: 0xEA99, gnome: "edit-clear-all-symbolic", kde: "edit-clear-all" },
        "calendar": { win: 0xE787, gnome: "x-office-calendar-symbolic", kde: "view-calendar" },
        // Discover: app lock and the Archive (SPEC §8).
        "lock": { win: 0xE72E, gnome: "system-lock-screen-symbolic", kde: "object-locked" },
        // photographer: culling, similar photos, Insights (Apple §15.2, §15.5, §16.5)
        "star": { win: 0xE734, gnome: "starred-symbolic", kde: "rating" },
        "pick": { win: 0xE930, gnome: "emblem-ok-symbolic", kde: "dialog-ok-apply" }, // linux-pass: emblem-checked is a filled badge
        "reject": { win: 0xEA39, gnome: "action-unavailable-symbolic", kde: "dialog-cancel" },
        "culling": { win: 0xE8B9, gnome: "view-paged-symbolic", kde: "view-preview" },
        "similar": { win: 0xE8F4, gnome: "edit-copy-symbolic", kde: "edit-copy" },
        "insights": { win: 0xE9D2, gnome: "power-profile-performance-symbolic", kde: "office-chart-bar" },
        // linux-polish: the window buttons of the GNOME header bar (client-side decorations).
        "window-close": { win: 0xE8BB, gnome: "window-close-symbolic", kde: "window-close-symbolic" },
        "window-minimize": { win: 0xE921, gnome: "window-minimize-symbolic", kde: "window-minimize-symbolic" },
        "window-maximize": { win: 0xE922, gnome: "window-maximize-symbolic", kde: "window-maximize-symbolic" },
        "window-restore": { win: 0xE923, gnome: "window-restore-symbolic", kde: "window-restore-symbolic" },
        // delight-a: Add from Phone, Guest Mode (SPEC-2026-11-27 §8.9, Apple §16.8).
        "phone": { win: 0xE8EA, gnome: "phone-symbolic", kde: "smartphone" },
        "guest": { win: 0xE77B, gnome: "avatar-default-symbolic", kde: "user-identity" },
        // organize: Import Library…, GPX geotagging, Rename…, smart album builder (Apple §15.7, §16.4).
        "import-library": { win: 0xE896, gnome: "document-import-symbolic", kde: "document-import" },
        "route": { win: 0xE816, gnome: "mark-location-symbolic", kde: "routeplanning" },
        "rename": { win: 0xE8AC, gnome: "document-edit-symbolic", kde: "edit-rename" },
        "smart-album": { win: 0xE71C, gnome: "funnel-symbolic", kde: "view-filter" },
        // Films: play a memory as a film, its style, its sound.
        "film": { win: 0xE8B2, gnome: "video-x-generic-symbolic", kde: "video-symbolic" }, // linux-pass
        "wand": { win: 0xE790, gnome: "applications-graphics-symbolic", kde: "draw-brush" },
        "volume": { win: 0xE767, gnome: "audio-volume-high-symbolic", kde: "audio-volume-high" },
        "mute": { win: 0xE74F, gnome: "audio-volume-muted-symbolic", kde: "audio-volume-muted" },
        // delight-b: collages, postcards, stickers, then and now, travel, prompts, family library.
        "collage": { win: 0xE8A9, gnome: "view-dual-symbolic", kde: "view-split-left-right" },
        "postcard": { win: 0xE715, gnome: "mail-send-symbolic", kde: "mail-send" },
        "mail": { win: 0xE715, gnome: "mail-unread-symbolic", kde: "mail-message" },
        "sticker": { win: 0xE76E, gnome: "face-smile-symbolic", kde: "smiley" }, // linux-pass: the emote is coloured
        "shuffle": { win: 0xE8B1, gnome: "media-playlist-shuffle-symbolic", kde: "media-playlist-shuffle" },
        "globe": { win: 0xE774, gnome: "globe-symbolic", kde: "globe" },
        "thennow": { win: 0xE823, gnome: "camera-switch-symbolic", kde: "view-history" }, // d8-quality: Memories has the clock
        "prompt": { win: 0xE722, gnome: "camera-photo-symbolic", kde: "camera-photo" },
        "family": { win: 0xE716, gnome: "system-users-symbolic", kde: "group" }
    })

    /// For controls' `icon.name`: the theme icon on Linux, nothing elsewhere.
    function iconName(name) {
        const spec = icons[name]
        if (!spec)
            return ""
        return isGnome ? spec.gnome : isKde ? spec.kde : ""
    }

    /// For controls' `icon.source`: the Fluent glyph on Windows, the bundled SVG otherwise.
    function iconSource(name) {
        const spec = icons[name]
        if (spec && hasFluentFont)
            return "image://glyph/" + spec.win.toString(16)
        return "qrc:/qt/qml/Nextcloud/Photos/icons/" + name + ".svg"
    }
}
