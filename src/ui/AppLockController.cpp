// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AppLockController.h"

#include "core/PinHash.h"
#include "core/Policy.h"
#include "core/Secrets.h"
#include "platform/PlatformAuth.h"

#include <QDateTime>
#include <QGuiApplication>
#include <QPointer>
#include <QSettings>
#include <QWindow>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
const QString pinKey = u"app-lock-pin"_s;
// Wrong PIN tries and the lock-out ("<failures> <lockedUntil>"), next to the PIN's hash in the keychain: settings files
// are easy to edit, the keychain is not.
const QString attemptsKey = u"app-lock-pin-attempts"_s;

double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

/// The app is away when it is hidden, closed to the tray (no window shown) or all its windows are minimised.
bool isAway(Qt::ApplicationState state)
{
    int visible = 0;
    int minimised = 0;
    for (QWindow *window : QGuiApplication::topLevelWindows()) {
        if (!window->isVisible() || window->type() == Qt::Popup || window->type() == Qt::ToolTip)
            continue;
        ++visible;
        if (window->visibility() == QWindow::Minimized)
            ++minimised;
    }
    return domain::isAppAway(state == Qt::ApplicationHidden || state == Qt::ApplicationSuspended, visible, minimised);
}
} // namespace

AppLockController *AppLockController::instance()
{
    static AppLockController *controller = new AppLockController(qApp);
    return controller;
}

AppLockController *AppLockController::create(QQmlEngine *, QJSEngine *)
{
    auto *controller = instance();
    QJSEngine::setObjectOwnership(controller, QJSEngine::CppOwnership);
    return controller;
}

AppLockController::AppLockController(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    domain::AppLockState::Settings lockSettings;
    lockSettings.enabled = settings.value(u"appLock/enabled"_s, false).toBool();
    lockSettings.timeout = settings.value(u"appLock/timeout"_s, 60).toDouble();
    m_state = domain::AppLockState(lockSettings);
    m_lockOnScreenLock = settings.value(u"appLock/onScreenLock"_s, true).toBool();
    m_hideNotificationContent = settings.value(u"appLock/hideNotificationContent"_s, false).toBool();
    m_pinHash = core::Secrets::read(pinKey).value_or(QString());
    if (!m_pinHash.isEmpty()) {
        const auto attempts = core::Secrets::read(attemptsKey).value_or(QString()).split(u' ');
        m_failures = attempts.value(0).toInt();
        m_lockedUntil = attempts.value(1).toDouble();
        // Earlier versions kept them in the settings: the stricter of both counts.
        if (settings.contains(u"appLock/failures"_s)) {
            m_failures = std::max(m_failures, settings.value(u"appLock/failures"_s, 0).toInt());
            m_lockedUntil = std::max(m_lockedUntil, settings.value(u"appLock/lockedUntil"_s, 0).toDouble());
            settings.remove(u"appLock/failures"_s);
            settings.remove(u"appLock/lockedUntil"_s);
            saveAttempts();
        }
    }
    // server-verify: an organisation's policy turns the lock on (once it can be unlocked: a PIN or the system's
    // authentication) and keeps it on (SPEC §5.1.8, Apple §5.1.9).
    m_enforced = core::Policy::load().enforcePasscodeLock;
    if (m_enforced && !m_pinHash.isEmpty() && !enabled())
        setEnabled(true);

    m_systemName = platform::systemAuthenticationName();
    // NCP_APPLOCK_NO_SYSTEM=1 pretends the system has no authentication (tests of the PIN path on a Mac or Windows PC).
    if (qEnvironmentVariableIntValue("NCP_APPLOCK_NO_SYSTEM") != 1) {
        platform::checkSystemAuthentication(this, [this](bool available) {
            m_systemAvailable = available;
            Q_EMIT systemChanged();
            if (m_enforced && available && !enabled()) // server-verify: policy enforce_passcode_lock
                setEnabled(true);
        });
    }
    m_screenLockDetectable = platform::watchScreenLock(this, [this] {
        const bool before = locked();
        m_state.screenLocked(m_lockOnScreenLock);
        relockArchive();
        setLocked(before);
    });

    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, &AppLockController::applicationStateChanged);
    // Closing the last window to the tray need not change the application state (on a Mac the app stays active), but
    // it does take the focus window away: look again then, and when a window comes back.
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this,
            [this] { applicationStateChanged(qGuiApp->applicationState()); });
    m_lockoutTimer.setInterval(1000);
    connect(&m_lockoutTimer, &QTimer::timeout, this, [this] {
        Q_EMIT lockoutChanged();
        if (lockoutRemaining() <= 0)
            m_lockoutTimer.stop();
    });
    if (lockoutRemaining() > 0)
        m_lockoutTimer.start();
}

int AppLockController::lockoutRemaining() const
{
    return std::max(0, int(std::ceil(m_lockedUntil - now())));
}

bool AppLockController::systemUsable() const
{
    return m_systemAvailable;
}

void AppLockController::saveSettings()
{
    QSettings settings;
    settings.setValue(u"appLock/enabled"_s, m_state.settings().enabled);
    settings.setValue(u"appLock/timeout"_s, m_state.settings().timeout);
    settings.setValue(u"appLock/onScreenLock"_s, m_lockOnScreenLock);
    settings.setValue(u"appLock/hideNotificationContent"_s, m_hideNotificationContent);
    Q_EMIT settingsChanged();
}

void AppLockController::setLocked(bool before)
{
    if (before != locked())
        Q_EMIT lockedChanged();
}

bool AppLockController::setEnabled(bool on)
{
    if (!on && m_enforced && enabled()) // server-verify: the policy keeps it on
        return true;
    if (on && !systemUsable() && !hasPin())
        return false;
    const bool before = locked();
    auto settings = m_state.settings();
    settings.enabled = on;
    m_state.setSettings(settings);
    saveSettings();
    setLocked(before);
    return true;
}

void AppLockController::setTimeout(int seconds)
{
    auto settings = m_state.settings();
    settings.timeout = std::max(0, seconds);
    m_state.setSettings(settings);
    saveSettings();
}

void AppLockController::setLockOnScreenLock(bool value)
{
    m_lockOnScreenLock = value;
    saveSettings();
}

void AppLockController::setHideNotificationContent(bool value)
{
    m_hideNotificationContent = value;
    saveSettings();
}

void AppLockController::setAuthenticating(bool value)
{
    if (m_authenticating == value)
        return;
    m_authenticating = value;
    Q_EMIT authenticatingChanged();
}

void AppLockController::setMessage(const QString &message)
{
    if (m_message == message)
        return;
    m_message = message;
    Q_EMIT messageChanged();
}

void AppLockController::applicationStateChanged(Qt::ApplicationState state)
{
    const bool before = locked();
    // The system's prompt takes the focus; that is not leaving the app.
    if (m_authenticating)
        return;
    if (state != Qt::ApplicationActive && m_archiveUnlocked)
        relockArchive();
    const bool away = isAway(state);
    if (away && !m_away)
        m_state.didGoAway(now());
    else if (!away && m_away)
        m_state.didComeBack(now());
    else if (!away && state == Qt::ApplicationActive)
        m_state.refresh(now());
    m_away = away;
    setLocked(before);
}

void AppLockController::lockNow()
{
    const bool before = locked();
    m_state.lock();
    relockArchive();
    setLocked(before);
}

void AppLockController::unlock()
{
    if (!locked() || m_authenticating || !systemUsable())
        return;
    setAuthenticating(true);
    setMessage({});
    platform::authenticate(tr("unlock Nextcloud Photos"), this, [this](bool granted, const QString &message) {
        setAuthenticating(false);
        if (!granted) {
            setMessage(message);
            return;
        }
        const bool before = locked();
        m_state.unlocked();
        m_away = false;
        setLocked(before);
    });
}

void AppLockController::saveAttempts()
{
    if (m_failures == 0 && m_lockedUntil == 0)
        core::Secrets::remove(attemptsKey);
    else
        core::Secrets::write(attemptsKey, QString::number(m_failures) + u' ' + QString::number(m_lockedUntil, 'f', 3));
}

void AppLockController::verifyPin(const QString &pin, std::function<void(bool)> done)
{
    // One check at a time: tries started while one runs would all be checked before the first failure counts.
    if (m_pinCheckRunning || lockoutRemaining() > 0 || m_pinHash.isEmpty()) {
        done(false);
        return;
    }
    m_pinCheckRunning = true;
    setAuthenticating(true);
    const QString stored = m_pinHash;
    QtConcurrent::run([pin, stored] { return core::PinHash::verify(pin, stored); }).then(this, [this, done](bool ok) {
        const bool changed = ok ? (m_failures != 0 || m_lockedUntil != 0) : true;
        if (ok) {
            m_failures = 0;
            m_lockedUntil = 0;
            setMessage({});
        } else {
            ++m_failures;
            const int wait = domain::AppLockPin::lockoutSeconds(m_failures);
            if (wait > 0) {
                m_lockedUntil = now() + wait;
                m_lockoutTimer.start();
            }
            setMessage(tr("Wrong PIN."));
        }
        if (changed)
            saveAttempts();
        m_pinCheckRunning = false;
        setAuthenticating(false);
        Q_EMIT lockoutChanged();
        done(ok);
    });
}

void AppLockController::unlockWithPin(const QString &pin)
{
    verifyPin(pin, [this](bool ok) {
        if (ok) {
            const bool before = locked();
            m_state.unlocked();
            m_away = false;
            setLocked(before);
        }
        Q_EMIT pinChecked(ok);
    });
}

bool AppLockController::isAcceptablePin(const QString &pin) const
{
    return domain::AppLockPin::isAcceptable(pin);
}

void AppLockController::setPin(const QString &pin)
{
    if (!domain::AppLockPin::isAcceptable(pin)) {
        setMessage(tr("Use at least 6 digits or characters."));
        Q_EMIT pinSaved(false);
        return;
    }
    setAuthenticating(true);
    QtConcurrent::run([pin] { return core::PinHash::make(pin); }).then(this, [this](const QString &hash) {
        setAuthenticating(false);
        QString error;
        if (!core::Secrets::write(pinKey, hash, &error)) {
            setMessage(tr("The PIN could not be saved in the keychain: %1").arg(error));
            Q_EMIT pinSaved(false);
            return;
        }
        m_pinHash = hash;
        m_failures = 0;
        m_lockedUntil = 0;
        saveAttempts();
        setMessage({});
        Q_EMIT pinChanged();
        if (m_enforced && !enabled()) // server-verify: policy enforce_passcode_lock, now that it can be unlocked
            setEnabled(true);
        Q_EMIT pinSaved(true);
    });
}

void AppLockController::removePin()
{
    if (m_enforced && !systemUsable()) // server-verify: the enforced lock's only way to unlock stays
        return;
    core::Secrets::remove(pinKey);
    m_pinHash.clear();
    m_failures = 0;
    m_lockedUntil = 0;
    saveAttempts();
    Q_EMIT pinChanged();
    // Without the system's authentication there is no way to unlock: the lock goes off too.
    if (!systemUsable() && enabled())
        setEnabled(false);
}

void AppLockController::authenticateArchive(const QString &reason)
{
    if (m_archiveUnlocked || m_authenticating)
        return;
    setMessage({});
    if (systemUsable()) {
        setAuthenticating(true);
        const QString why = reason.isEmpty() ? tr("open the Archive") : reason;
        platform::authenticate(why, this, [this](bool granted, const QString &message) {
            setAuthenticating(false);
            if (!granted) {
                setMessage(message);
                return;
            }
            m_archiveUnlocked = true;
            Q_EMIT archiveChanged();
        });
        return;
    }
    if (hasPin())
        Q_EMIT archivePinRequired();
    else
        Q_EMIT archivePinSetupRequired();
}

void AppLockController::unlockArchiveWithPin(const QString &pin)
{
    verifyPin(pin, [this](bool ok) {
        if (ok) {
            m_archiveUnlocked = true;
            Q_EMIT archiveChanged();
        }
        Q_EMIT pinChecked(ok);
    });
}

void AppLockController::relockArchive()
{
    if (!m_archiveUnlocked)
        return;
    m_archiveUnlocked = false;
    Q_EMIT archiveChanged();
}

} // namespace ncp::ui
