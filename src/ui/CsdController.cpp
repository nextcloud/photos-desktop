// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CsdController.h"

#include <QGuiApplication>
#include <QLoggingCategory>
#include <QProcess>
#include <QStandardPaths>

#ifdef NCP_HAVE_LINUX_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcCsd, "ncp.csd")

namespace ncp::ui {

namespace {
const QString wmGroup = u"org.gnome.desktop.wm.preferences"_s;
const QString layoutKey = u"button-layout"_s;

/// The look as AppModel::detectDesktop() chooses it (the singleton is created by the QML engine, before it is asked).
QString currentDesktop()
{
    const QString forced = qEnvironmentVariable("NCP_LOOK");
    if (!forced.isEmpty())
        return forced;
#if defined(Q_OS_WIN)
    return u"windows"_s;
#elif defined(Q_OS_MACOS)
    return u"macos"_s;
#else
    const QString current = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    if (current.contains(u"kde"_s) || qEnvironmentVariableIsSet("KDE_FULL_SESSION"))
        return u"kde"_s;
    return u"gnome"_s;
#endif
}
} // namespace

bool CsdController::enabledForDesktop(const QString &desktop)
{
    const QString forced = qEnvironmentVariable("NCP_CSD");
    if (forced == u"0"_s)
        return false;
    if (forced == u"1"_s)
        return true;
#ifdef Q_OS_LINUX
    // Frameless windows mean nothing on the test platforms.
    const QString platform = QGuiApplication::platformName();
    if (platform == u"offscreen"_s || platform == u"minimal"_s)
        return false;
    return desktop == u"gnome"_s;
#else
    Q_UNUSED(desktop)
    return false;
#endif
}

CsdController::CsdController(QObject *parent)
    : QObject(parent)
    , m_enabled(enabledForDesktop(currentDesktop()))
{
    // Transparent corners need a compositor: always there on Wayland, and with GNOME's Mutter on X11. Other GTK desktops
    // on X11 (Xfce, MATE, Cinnamon without compositing) get square corners instead of black ones.
    const QString session = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    m_rounded = QGuiApplication::platformName().startsWith(u"wayland"_s) || session.contains(u"gnome"_s) ||
                session.contains(u"budgie"_s) || session.contains(u"pantheon"_s) || qEnvironmentVariable("NCP_CSD") == u"1"_s;

    apply(QString(), u"default"_s);
    if (!m_enabled)
        return;
    const QString forced = qEnvironmentVariable("NCP_CSD_BUTTONS");
    if (!forced.isEmpty()) {
        apply(forced, u"environment"_s);
        return;
    }
    readPortal();
}

void CsdController::apply(const QString &layout, const QString &source)
{
    const auto buttons = domain::parseButtonLayout(layout);
    if (buttons == m_buttons && source == m_source)
        return;
    m_buttons = buttons;
    m_source = source;
    qCDebug(lcCsd) << "window buttons from" << source << "start" << m_buttons.start << "end" << m_buttons.end;
    Q_EMIT buttonsChanged();
}

void CsdController::readPortal()
{
#ifdef NCP_HAVE_LINUX_DBUS
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        readGSettings();
        return;
    }
    const QString service = u"org.freedesktop.portal.Desktop"_s;
    const QString path = u"/org/freedesktop/portal/desktop"_s;
    const QString interface = u"org.freedesktop.portal.Settings"_s;
    bus.connect(service, path, interface, u"SettingChanged"_s, this, SLOT(portalSettingChanged(QString,QString,QDBusVariant)));
    // `Read` (version 1) answers on every portal version; its value is a variant in a variant.
    auto message = QDBusMessage::createMethodCall(service, path, interface, u"Read"_s);
    message << wmGroup << layoutKey;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, 2000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusVariant> reply = *watcher;
        if (reply.isError()) {
            qCDebug(lcCsd) << "settings portal:" << reply.error().message();
            readGSettings();
            return;
        }
        QVariant value = reply.value().variant();
        if (value.canConvert<QDBusVariant>())
            value = value.value<QDBusVariant>().variant();
        apply(value.toString(), u"portal"_s);
    });
#else
    readGSettings();
#endif
}

void CsdController::readGSettings()
{
    const QString gsettings = QStandardPaths::findExecutable(u"gsettings"_s);
    if (gsettings.isEmpty())
        return;
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        if (status == QProcess::NormalExit && code == 0)
            apply(QString::fromUtf8(process->readAllStandardOutput()), u"gsettings"_s);
    });
    connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
    process->start(gsettings, {u"get"_s, wmGroup, layoutKey});
}

#ifdef NCP_HAVE_LINUX_DBUS
void CsdController::portalSettingChanged(const QString &group, const QString &key, const QDBusVariant &value)
{
    if (group == wmGroup && key == layoutKey)
        apply(value.variant().toString(), u"portal"_s);
}
#endif

} // namespace ncp::ui
