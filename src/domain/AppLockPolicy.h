// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The rules of the app lock (SPEC §10, Apple §8): when the app locks (at start, after being away for the chosen time,
// on screen lock), how long a wrong PIN locks out, which PINs are allowed. No I/O, no GUI.
// Ported from photos-apple: PhotosCore/AppLock.swift (the state part).

#pragma once

#include <QString>

#include <optional>

namespace ncp::domain {

class AppLockState
{
public:
    struct Settings
    {
        bool enabled = false;
        /// Seconds away before the app locks; 0 = immediately.
        double timeout = 60;
    };

    AppLockState() = default;
    explicit AppLockState(Settings settings);

    const Settings &settings() const { return m_settings; }
    /// The setting was changed. Switching it on does not lock at once (the user is looking at the app); off ends a lock.
    void setSettings(const Settings &settings);

    bool isLocked() const { return m_locked; }
    /// Locked and app lock on: nothing of the account may be shown.
    bool requiresUnlock() const { return m_locked && m_settings.enabled; }

    /// The app went away (all windows in the background). Not while the system's authentication prompt is up.
    void didGoAway(double now, bool authenticating = false);
    /// Locks when the app has been away for the chosen time.
    void refresh(double now);
    /// The app is back in front.
    void didComeBack(double now);
    /// The screen was locked: locks at once when "on screen lock" is chosen.
    void screenLocked(bool lockOnScreenLock);
    /// Locks now (the "Lock Now" command).
    void lock();
    void unlocked();

private:
    Settings m_settings;
    bool m_locked = false;
    std::optional<double> m_awaySince;
};

/// The app is away when it is hidden, when no window is shown (closed to the tray) or when every shown window is
/// minimised: a window in the background, not merely another app in front (as the Apple Mac app).
bool isAppAway(bool appHidden, int visibleWindows, int minimisedWindows);

namespace AppLockPin {
/// At least 6 digits, or a passphrase of at least 6 characters that is not only digits (SPEC §10).
bool isAcceptable(const QString &pin);
/// Seconds to wait after `failures` wrong PINs in a row: none for the first 4, then 30 s, 1 min, 5 min, 15 min, 1 h.
int lockoutSeconds(int failures);
} // namespace AppLockPin

} // namespace ncp::domain
