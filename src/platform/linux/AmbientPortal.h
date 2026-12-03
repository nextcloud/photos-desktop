// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The XDG desktop portals of the ambient features (SPEC-2026-11-27 §8.8): Wallpaper (`SetWallpaperFile` with a file
// descriptor), Inhibit (keep the display on) as the fallback of `org.freedesktop.ScreenSaver`, and Settings (reduce
// motion).

#pragma once

#include <QObject>
#include <QVariantMap>

#include <functional>
#include <optional>

namespace ncp::platform {

class AmbientPortal : public QObject
{
    Q_OBJECT
public:
    /// Sets the wallpaper: `setOn` "background", "lockscreen" or "both". `done(ok, message)` runs on `context`'s thread.
    static void setWallpaper(const QString &file, const QString &setOn, QObject *context,
                             std::function<void(bool, const QString &)> done);
    /// Keeps the display on: a cookie of `org.freedesktop.ScreenSaver` (> 0), or a portal request handle in `handle`.
    static bool inhibit(const QString &reason, quint32 *cookie, QString *handle);
    static void uninhibit(quint32 cookie, const QString &handle);
    /// GNOME's `org.gnome.desktop.interface enable-animations` through the Settings portal; nothing when unknown.
    static std::optional<bool> animationsEnabled();

private Q_SLOTS:
    void response(uint code, const QVariantMap &results);

private:
    explicit AmbientPortal(QObject *context, std::function<void(bool, const QString &)> done);
    std::function<void(bool, const QString &)> m_done;
    bool m_answered = false;
};

} // namespace ncp::platform
