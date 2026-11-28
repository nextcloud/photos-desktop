// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AmbientPortal.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QFile>
#include <QPointer>
#include <QTimer>
#include <QUuid>

#include <optional>

using namespace Qt::StringLiterals;

namespace ncp::platform {

namespace {
const QString portalService = u"org.freedesktop.portal.Desktop"_s;
const QString portalPath = u"/org/freedesktop/portal/desktop"_s;

/// The request object the portal will create for `token` (so its Response can be watched before the call).
QString requestPath(const QString &token)
{
    QString sender = QDBusConnection::sessionBus().baseService();
    sender.remove(0, 1); // the leading ':'
    sender.replace(u'.', u'_');
    return u"/org/freedesktop/portal/desktop/request/"_s + sender + u'/' + token;
}

QString newToken()
{
    return u"ncp_"_s + QUuid::createUuid().toString(QUuid::Id128).left(12);
}
} // namespace

AmbientPortal::AmbientPortal(QObject *context, std::function<void(bool, const QString &)> done)
    : QObject(context)
    , m_done(std::move(done))
{
}

void AmbientPortal::response(uint code, const QVariantMap &)
{
    if (m_answered)
        return;
    m_answered = true;
    // 0 success, 1 cancelled by the user, 2 other; 3 (ours) the portal has no wallpaper service.
    m_done(code == 0, code == 0 ? QString()
                      : code == 1 ? QCoreApplication::translate("AmbientDesktop", "The picture was not changed.")
                      : code == 3 ? QCoreApplication::translate("AmbientDesktop", "The desktop's wallpaper service is not available.")
                                  : QCoreApplication::translate("AmbientDesktop", "The desktop did not accept the picture."));
    deleteLater();
}

void AmbientPortal::setWallpaper(const QString &file, const QString &setOn, QObject *context,
                                 std::function<void(bool, const QString &)> done)
{
    auto bus = QDBusConnection::sessionBus();
    QFile picture(file);
    if (!bus.isConnected() || !picture.open(QIODevice::ReadOnly)) {
        done(false, QCoreApplication::translate("AmbientDesktop", "The desktop's wallpaper service is not available."));
        return;
    }
    auto *receiver = new AmbientPortal(context, std::move(done));
    const QString token = newToken();
    bus.connect(portalService, requestPath(token), u"org.freedesktop.portal.Request"_s, u"Response"_s, receiver,
                SLOT(response(uint, QVariantMap)));
    auto message = QDBusMessage::createMethodCall(portalService, portalPath, u"org.freedesktop.portal.Wallpaper"_s,
                                                  u"SetWallpaperFile"_s);
    // The descriptor is duplicated into the message; the file can be closed afterwards.
    message << QString() << QVariant::fromValue(QDBusUnixFileDescriptor(picture.handle()))
            << QVariantMap{{u"show-preview"_s, false}, {u"set-on"_s, setOn}, {u"handle_token"_s, token}};
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), receiver);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, receiver, [receiver, watcher] {
        watcher->deleteLater();
        const QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (reply.isError()) {
            // linux-pass: a portal without a Wallpaper backend (GTK's, under KDE without Plasma's) or none at all.
            const auto type = reply.error().type();
            const bool missing = type == QDBusError::UnknownMethod || type == QDBusError::UnknownInterface ||
                                 type == QDBusError::UnknownObject || type == QDBusError::ServiceUnknown;
            QMetaObject::invokeMethod(receiver, "response", Q_ARG(uint, missing ? 3u : 2u), Q_ARG(QVariantMap, QVariantMap()));
        }
    });
    // A portal that never answers: give up after a minute (the picture may still have been set).
    QTimer::singleShot(60'000, receiver, [receiver] {
        QMetaObject::invokeMethod(receiver, "response", Q_ARG(uint, 2u), Q_ARG(QVariantMap, QVariantMap()));
    });
}

bool AmbientPortal::inhibit(const QString &reason, quint32 *cookie, QString *handle)
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    auto message = QDBusMessage::createMethodCall(u"org.freedesktop.ScreenSaver"_s, u"/org/freedesktop/ScreenSaver"_s,
                                                  u"org.freedesktop.ScreenSaver"_s, u"Inhibit"_s);
    message << QCoreApplication::applicationName() << reason;
    const QDBusMessage reply = bus.call(message, QDBus::Block, 2000);
    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
        *cookie = reply.arguments().constFirst().toUInt();
        return true;
    }
    // The Inhibit portal: flag 8 is "idle" (the screen saver and blanking).
    auto portal = QDBusMessage::createMethodCall(portalService, portalPath, u"org.freedesktop.portal.Inhibit"_s, u"Inhibit"_s);
    portal << QString() << 8u << QVariantMap{{u"reason"_s, reason}};
    const QDBusMessage portalReply = bus.call(portal, QDBus::Block, 2000);
    if (portalReply.type() == QDBusMessage::ReplyMessage && !portalReply.arguments().isEmpty()) {
        *handle = qvariant_cast<QDBusObjectPath>(portalReply.arguments().constFirst()).path();
        return !handle->isEmpty();
    }
    return false;
}

void AmbientPortal::uninhibit(quint32 cookie, const QString &handle)
{
    auto bus = QDBusConnection::sessionBus();
    if (cookie > 0) {
        auto message = QDBusMessage::createMethodCall(u"org.freedesktop.ScreenSaver"_s, u"/org/freedesktop/ScreenSaver"_s,
                                                      u"org.freedesktop.ScreenSaver"_s, u"UnInhibit"_s);
        message << cookie;
        bus.asyncCall(message);
    }
    if (!handle.isEmpty())
        bus.asyncCall(QDBusMessage::createMethodCall(portalService, handle, u"org.freedesktop.portal.Request"_s, u"Close"_s));
}

std::optional<bool> AmbientPortal::animationsEnabled()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return std::nullopt;
    auto message = QDBusMessage::createMethodCall(portalService, portalPath, u"org.freedesktop.portal.Settings"_s, u"ReadOne"_s);
    message << u"org.gnome.desktop.interface"_s << u"enable-animations"_s;
    const QDBusMessage reply = bus.call(message, QDBus::Block, 1000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return std::nullopt;
    QVariant value = reply.arguments().constFirst();
    // Unwrap nested variants (`Read` wraps twice, `ReadOne` once).
    while (value.canConvert<QDBusVariant>() && value.metaType() == QMetaType::fromType<QDBusVariant>())
        value = qvariant_cast<QDBusVariant>(value).variant();
    if (value.metaType().id() != QMetaType::Bool)
        return std::nullopt;
    return value.toBool();
}

} // namespace ncp::platform
