// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The operating system's side of the ambient features (SPEC-2026-11-27 §8.8, Apple §16.8): setting the desktop and
// lock-screen picture, keeping the display awake while the photo frame shows, and the system's "reduce motion" setting.
// - Linux: the XDG Wallpaper portal (`SetWallpaperFile` with a file descriptor; desktop, lock screen or both on GNOME
//   and Plasma), `org.freedesktop.ScreenSaver.Inhibit` (else the Inhibit portal), GNOME's `enable-animations` through
//   the Settings portal and Plasma's `AnimationDurationFactor`.
// - Windows: `IDesktopWallpaper` (every monitor, "Fill") and `LockScreen.SetImageFileAsync` (where Windows refuses it,
//   desktop only), `SetThreadExecutionState`, `SPI_GETCLIENTAREAANIMATION`. win-verify: both set and read back on
//   GitHub's Windows runners without package identity (tests/test_win_platform.cpp).
// - macOS (development build): `NSWorkspace setDesktopImageURL` on every screen (no lock-screen API), an IOKit
//   power assertion, `accessibilityDisplayShouldReduceMotion`.
// The Windows and Linux parts are unverified on the development Mac (compile-checked where possible).

#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <memory>

namespace ncp::platform {

namespace AmbientDesktop {

enum Target { Desktop = 1, LockScreen = 2, Both = Desktop | LockScreen };

/// What the system lets the app set.
struct Support
{
    bool desktop = false;
    bool lockScreen = false;
    /// Why something is missing, for Settings.
    QString note;
};
Support support();

/// Sets `file` (a JPEG in the app's data folder) as the picture of `targets`. `done(ok, message)` runs on `context`'s
/// thread (the portal and WinRT answer later). With `NCP_WALLPAPER_DRY_RUN=1` nothing is changed (tests, screenshots).
void setPicture(const QString &file, int targets, QObject *context, std::function<void(bool ok, const QString &message)> done);

/// The system asks for less motion (cross-fades and moving covers stay still). Read once, then cached; the
/// environment variable `NCP_REDUCE_MOTION=1|0` overrides it.
bool reduceMotion();

} // namespace AmbientDesktop

/// Keeps the display on while it lives (the photo frame, SPEC-2026-11-27 §8.8). Released in the destructor.
class FrameAwake
{
public:
    explicit FrameAwake(const QString &reason);
    ~FrameAwake();
    FrameAwake(const FrameAwake &) = delete;
    FrameAwake &operator=(const FrameAwake &) = delete;
    /// Whether the system took the request (where that is known).
    bool isHeld() const { return m_held; }

private:
    bool m_held = false;
    [[maybe_unused]] quint32 m_cookie = 0;
    [[maybe_unused]] QString m_portalHandle;
    [[maybe_unused]] quint32 m_macAssertion = 0;
};

} // namespace ncp::platform
