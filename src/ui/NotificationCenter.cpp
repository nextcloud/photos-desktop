// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "NotificationCenter.h"

#include "AppLockController.h"
#include "core/NotificationWatcher.h"
#include "platform/DesktopNotifier.h"

#include <QSettings>


using namespace Qt::StringLiterals;

namespace ncp::ui {

NotificationCenter::NotificationCenter(QObject *parent)
    : QObject(parent), m_watcher(new core::NotificationWatcher(this)), m_notifier(new platform::DesktopNotifier(this))
{
    m_syncDebounce.setSingleShot(true);
    m_syncDebounce.setInterval(3000);
    connect(&m_syncDebounce, &QTimer::timeout, this, [this] {
        if (m_session)
            m_session->syncNow();
    });
    connect(m_watcher, &core::NotificationWatcher::modeChanged, this, &NotificationCenter::setMode);
    connect(m_watcher, &core::NotificationWatcher::filesChanged, &m_syncDebounce, qOverload<>(&QTimer::start));
    connect(m_watcher, &core::NotificationWatcher::lastSeenChanged, this, [this](qint64 id) {
        if (m_session)
            QSettings().setValue(settingsKey(), id);
    });
    connect(m_watcher, &core::NotificationWatcher::arrived, this,
            [this](const std::vector<net::Notifications::ServerNotification> &fresh) {
                auto *lock = AppLockController::instance();
                const bool hide = lock->locked() || lock->hideNotificationContent();
                for (const auto &n : fresh) {
                    const QString title = hide ? tr("Nextcloud Photos") : n.subject;
                    const QString body = hide ? tr("You have a new notification.") : n.message;
                    m_notifier->show(title, body, n.objectType + u'\n' + n.objectId);
                }
            });
    connect(m_notifier, &platform::DesktopNotifier::activated, this, [this](const QString &key) {
        Q_EMIT activated(key.section(u'\n', 0, 0), key.section(u'\n', 1));
    });
}

NotificationCenter::~NotificationCenter()
{
    m_watcher->stop();
}

void NotificationCenter::sessionBound()
{
    restart();
}

void NotificationCenter::setMode(const QString &mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    Q_EMIT modeChanged();
}

QString NotificationCenter::settingsKey() const
{
    // Per account; the id has spaces and slashes.
    return u"notifications/"_s + QString::fromLatin1(QUrl::toPercentEncoding(m_session->accountId())) + u"/lastSeenId"_s;
}

void NotificationCenter::restart()
{
    m_watcher->stop();
    if (!m_session || m_session->signedOut()) {
        setMode(u"off"_s);
        return;
    }
    const auto &features = m_session->features();
    const bool notifications = features.has(ServerFeature::Notifications);
    if (!notifications)
        setMode(u"off"_s);
    m_watcher->start(m_session->connection(), notifications, features.has(ServerFeature::NotifyPush),
                     QSettings().value(settingsKey(), -1).toLongLong());
}

void NotificationCenter::fetchNow()
{
    m_watcher->fetchNow();
}

} // namespace ncp::ui
