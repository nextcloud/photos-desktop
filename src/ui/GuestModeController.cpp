// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "GuestModeController.h"

#include "AppLockController.h"
#include "platform/PlatformAuth.h"

#include <QCoreApplication>
#include <QSettings>

using namespace Qt::StringLiterals;

namespace ncp::ui {

GuestModeController *GuestModeController::instance()
{
    static auto *controller = new GuestModeController(qApp);
    return controller;
}

GuestModeController *GuestModeController::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
    return instance();
}

GuestModeController::GuestModeController(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    settings.beginGroup(u"guestMode"_s);
    m_active = settings.value(u"active"_s, false).toBool();
    m_albumIds = settings.value(u"albums"_s).toStringList();
    m_albumTitles = settings.value(u"titles"_s).toStringList();
    m_accountId = settings.value(u"account"_s).toString();
    settings.endGroup();
    if (m_albumIds.isEmpty())
        m_active = false;
    auto *lock = AppLockController::instance();
    connect(lock, &AppLockController::pinChanged, this, &GuestModeController::protectionChanged);
    connect(lock, &AppLockController::systemChanged, this, &GuestModeController::protectionChanged);
}

bool GuestModeController::protectedExit() const
{
    auto *lock = AppLockController::instance();
    return lock->systemAuthAvailable() || lock->hasPin();
}

void GuestModeController::save()
{
    QSettings settings;
    settings.beginGroup(u"guestMode"_s);
    settings.setValue(u"active"_s, m_active);
    settings.setValue(u"albums"_s, m_albumIds);
    settings.setValue(u"titles"_s, m_albumTitles);
    settings.setValue(u"account"_s, m_accountId);
    settings.endGroup();
}

void GuestModeController::start(const QStringList &albumIds, const QStringList &titles, const QString &accountId)
{
    if (albumIds.isEmpty())
        return;
    m_albumIds = albumIds;
    m_albumTitles = titles;
    while (m_albumTitles.size() < m_albumIds.size())
        m_albumTitles.append(m_albumIds.at(m_albumTitles.size()).section(u':', 1));
    m_accountId = accountId;
    m_active = true;
    save();
    Q_EMIT activeChanged();
}

void GuestModeController::setEnding(bool ending, const QString &message)
{
    m_ending = ending;
    m_message = message;
    Q_EMIT endingChanged();
}

void GuestModeController::finish()
{
    setEnding(false);
    m_active = false;
    save();
    Q_EMIT activeChanged();
}

void GuestModeController::requestEnd()
{
    if (!m_active || m_ending)
        return;
    auto *lock = AppLockController::instance();
    if (lock->systemAuthAvailable()) {
        setEnding(true);
        platform::authenticate(tr("end Guest Mode"), this, [this](bool granted, const QString &message) {
            if (granted)
                finish();
            else
                setEnding(false, message);
        });
        return;
    }
    if (lock->hasPin()) {
        Q_EMIT pinRequired();
        return;
    }
    // Nothing protects the mode on this computer (the start sheet said so).
    finish();
}

void GuestModeController::endWithPin(const QString &pin)
{
    if (!m_active)
        return;
    setEnding(true);
    AppLockController::instance()->checkOwnerPin(pin, [this](bool ok) {
        if (ok)
            finish();
        else
            setEnding(false, tr("Wrong PIN."));
    });
}

} // namespace ncp::ui
