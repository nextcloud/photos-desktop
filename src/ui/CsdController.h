// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Client-side decorations for the GNOME look (SPEC §6.3): GNOME and other GTK desktops draw the window's title bar in
// the app (a header bar). The windows are frameless there; their headers move, maximise and resize the window, and show
// the window buttons GNOME asks for in `org.gnome.desktop.wm.preferences button-layout` — read through the Settings
// portal (Flatpak and GNOME 42+), else with `gsettings`, else GNOME's default (close only). Follows changes of the
// setting while running. KDE Plasma, Windows and the Mac keep their system title bars.
//
// NCP_CSD=0 turns client-side decorations off, NCP_CSD=1 on in every look (for testing); NCP_CSD_BUTTONS sets the
// layout ("close,minimize,maximize:").

#pragma once

#include "domain/HeaderBarLayout.h"

#include <QObject>
#include <QQmlEngine>
#include <QStringList>

#ifdef NCP_HAVE_LINUX_DBUS
#include <QDBusVariant>
#endif

namespace ncp::ui {

class CsdController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Csd)
    QML_SINGLETON
    /// The app draws its own title bars (GNOME look on Linux).
    Q_PROPERTY(bool enabled READ enabled CONSTANT)
    /// The window may have transparent, rounded corners (a compositor is certain: Wayland, or GNOME on X11).
    Q_PROPERTY(bool roundedCorners READ roundedCorners CONSTANT)
    /// Window buttons at the start (left) and end (right): "close", "minimize", "maximize".
    Q_PROPERTY(QStringList startButtons READ startButtons NOTIFY buttonsChanged)
    Q_PROPERTY(QStringList endButtons READ endButtons NOTIFY buttonsChanged)
    /// Where the layout came from: "portal", "gsettings", "environment" or "default" (diagnostics, automation).
    Q_PROPERTY(QString layoutSource READ layoutSource NOTIFY buttonsChanged)

public:
    explicit CsdController(QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    bool roundedCorners() const { return m_enabled && m_rounded; }
    QStringList startButtons() const { return m_buttons.start; }
    QStringList endButtons() const { return m_buttons.end; }
    QString layoutSource() const { return m_source; }

    /// The setting decided at start, before any window exists (main.cpp needs it for the windows' alpha channel).
    static bool enabledForDesktop(const QString &desktop);

Q_SIGNALS:
    void buttonsChanged();

private Q_SLOTS:
#ifdef NCP_HAVE_LINUX_DBUS
    void portalSettingChanged(const QString &group, const QString &key, const QDBusVariant &value);
#endif

private:
    void apply(const QString &layout, const QString &source);
    void readPortal();
    void readGSettings();

    bool m_enabled = false;
    bool m_rounded = false;
    domain::HeaderBarButtons m_buttons;
    QString m_source;
};

} // namespace ncp::ui
