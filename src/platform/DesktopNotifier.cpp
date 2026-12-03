// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DesktopNotifier.h"

#include <QGuiApplication>
#include <QIcon>
#include <QSystemTrayIcon>

#ifdef NCP_HAVE_LINUX_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif

using namespace Qt::StringLiterals;

namespace ncp::platform {

DesktopNotifier::DesktopNotifier(QObject *parent)
    : QObject(parent)
{
}

DesktopNotifier::~DesktopNotifier()
{
    delete m_tray;
}

void DesktopNotifier::show(const QString &title, const QString &body, const QString &key)
{
    if (showOnBus(title, body, key))
        return;
    showOnTray(title, body, key);
}

void DesktopNotifier::showOnTray(const QString &title, const QString &body, const QString &key)
{
    if (!m_tray) {
        m_tray = new QSystemTrayIcon(QGuiApplication::windowIcon());
        connect(m_tray, &QSystemTrayIcon::messageClicked, this, [this] { Q_EMIT activated(m_lastKey); });
    }
#ifdef Q_OS_WIN
    // Windows shows balloons (as toasts) only for a visible tray icon.
    m_tray->setVisible(true);
#endif
    m_lastKey = key;
    m_tray->showMessage(title, body, QGuiApplication::windowIcon(), 10'000);
}

bool DesktopNotifier::showOnBus(const QString &title, const QString &body, const QString &key)
{
#ifdef NCP_HAVE_LINUX_DBUS
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    const QString service = u"org.freedesktop.Notifications"_s;
    const QString path = u"/org/freedesktop/Notifications"_s;
    if (!m_listening) {
        bus.connect(service, path, service, u"ActionInvoked"_s, this, SLOT(actionInvoked(uint,QString)));
        m_listening = true;
    }
    auto message = QDBusMessage::createMethodCall(service, path, service, u"Notify"_s);
    const QVariantMap hints{{u"desktop-entry"_s, u"com.nextcloud.photos"_s}};
    // The body may carry markup (freedesktop notification spec): the server's text is plain, so escape what is markup
    // (only &, <, >: the entities every notification server knows).
    QString plainBody = body;
    plainBody.replace(u'&', u"&amp;"_s).replace(u'<', u"&lt;"_s).replace(u'>', u"&gt;"_s);
    message << QGuiApplication::applicationDisplayName() << uint(0) << u"com.nextcloud.photos"_s << title << plainBody
            << QStringList{u"default"_s, tr("Open")} << hints << int(-1);
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, title, body, key] {
        QDBusPendingReply<uint> reply = *watcher;
        if (reply.isValid())
            m_keys.insert(reply.value(), key);
        else
            showOnTray(title, body, key); // linux-polish: no notification server on the bus
        watcher->deleteLater();
    });
    return true;
#else
    Q_UNUSED(title)
    Q_UNUSED(body)
    Q_UNUSED(key)
    return false;
#endif
}

void DesktopNotifier::actionInvoked(uint id, const QString &action)
{
    Q_UNUSED(action)
    const auto it = m_keys.constFind(id);
    if (it != m_keys.constEnd())
        Q_EMIT activated(*it);
}

} // namespace ncp::platform
