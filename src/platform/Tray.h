// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The tray icon (SPEC §4.4): state and progress in the tooltip, a menu with Open, Back Up Now, Pause for 1 hour /
// until tomorrow / Resume, device imports and Quit; device notifications. QSystemTrayIcon is a StatusNotifierItem on
// KDE; GNOME shows it only with the AppIndicator extension (without it the app keeps running and is reachable from
// the launcher). The Windows taskbar progress ring is a follow-up.

#pragma once

#include <QObject>
#include <QPointer>

#include <functional>

class QAction;
class QMenu;
class QSystemTrayIcon;

namespace ncp::core {
class BackupModel;
}

namespace ncp::platform {

class Tray : public QObject
{
    Q_OBJECT
public:
    Tray(core::BackupModel *backup, std::function<void()> showWindow, QObject *parent = nullptr);
    ~Tray() override;

    bool isAvailable() const;
    bool isVisible() const;
    /// A notification from the tray (device plugged in, import finished); false when there is no tray.
    bool notify(const QString &title, const QString &text);
    /// The menu's entries (automation and tests): text and enabled state.
    QStringList menuEntries() const;
    // delight-a (SPEC-2026-11-27 §8.8, Apple §16.8): the wallpaper shuffle keeps the tray (and the app) running and
    // adds "Next Wallpaper"; Guest Mode leaves only Open and Quit in the menu.
    void setWallpaperShuffle(bool on, std::function<void()> next);
    void setRestricted(bool restricted);
    /// What "Quit" does instead of quitting at once (asking first while uploads run).
    void setQuitHandler(std::function<void()> quit) { m_quit = std::move(quit); }

private:
    void update();
    void rebuildDevices();

    core::BackupModel *m_backup;
    std::function<void()> m_showWindow;
    std::function<void()> m_quit;
    QSystemTrayIcon *m_icon = nullptr;
    QMenu *m_menu = nullptr;
    QAction *m_state = nullptr;
    QAction *m_backUpNow = nullptr;
    QAction *m_pauseHour = nullptr;
    QAction *m_pauseTomorrow = nullptr;
    QAction *m_resume = nullptr;
    QAction *m_devicesSeparator = nullptr;
    QList<QAction *> m_deviceActions;
    QString m_lastDevice;
    QAction *m_nextWallpaper = nullptr; // delight-a
    bool m_wallpaperShuffle = false;
    bool m_restricted = false;
};

} // namespace ncp::platform
