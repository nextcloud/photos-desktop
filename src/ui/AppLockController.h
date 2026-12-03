// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The app lock and the Archive's authentication for QML (SPEC §10, §7.13; Apple §8, §7.13): one state for the whole
// process, so every window follows it. Unlocks with the system (Windows Hello, Touch ID / password on the Mac) or the
// app PIN (Linux, and where the system has nothing set up), with lock-out delays after wrong PINs.
// Settings: app lock on/off, "lock after" (immediately, 1, 5, 15 minutes), on screen lock, hide photo content in
// notifications. Per device, in QSettings (`appLock/…`); the PIN's hash and the count of wrong tries are in the
// keychain.

#pragma once

#include "domain/AppLockPolicy.h"

#include <QObject>
#include <QQmlEngine>
#include <QTimer>

#include <functional>

namespace ncp::ui {

class AppLockController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(AppLock)
    QML_SINGLETON
    Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
    Q_PROPERTY(int timeout READ timeout WRITE setTimeout NOTIFY settingsChanged)
    Q_PROPERTY(bool lockOnScreenLock READ lockOnScreenLock WRITE setLockOnScreenLock NOTIFY settingsChanged)
    Q_PROPERTY(bool hideNotificationContent READ hideNotificationContent WRITE setHideNotificationContent NOTIFY settingsChanged)
    Q_PROPERTY(bool locked READ locked NOTIFY lockedChanged)
    Q_PROPERTY(bool authenticating READ authenticating NOTIFY authenticatingChanged)
    Q_PROPERTY(bool hasPin READ hasPin NOTIFY pinChanged)
    Q_PROPERTY(bool systemAuthAvailable READ systemAuthAvailable NOTIFY systemChanged)
    Q_PROPERTY(QString systemAuthName READ systemAuthName NOTIFY systemChanged)
    Q_PROPERTY(bool screenLockDetectable READ screenLockDetectable NOTIFY systemChanged)
    Q_PROPERTY(int lockoutRemaining READ lockoutRemaining NOTIFY lockoutChanged)
    Q_PROPERTY(bool archiveUnlocked READ archiveUnlocked NOTIFY archiveChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    /// server-verify: the policy `enforce_passcode_lock` (SPEC §5.1.8): the lock is on and can't be turned off.
    Q_PROPERTY(bool enforced READ enforced CONSTANT)

public:
    /// The one instance (QML gets it through `create`).
    static AppLockController *instance();
    static AppLockController *create(QQmlEngine *, QJSEngine *);

    bool enabled() const { return m_state.settings().enabled; }
    int timeout() const { return int(m_state.settings().timeout); }
    void setTimeout(int seconds);
    bool lockOnScreenLock() const { return m_lockOnScreenLock; }
    void setLockOnScreenLock(bool value);
    bool hideNotificationContent() const { return m_hideNotificationContent; }
    void setHideNotificationContent(bool value);
    bool locked() const { return m_state.requiresUnlock(); }
    bool authenticating() const { return m_authenticating; }
    bool hasPin() const { return !m_pinHash.isEmpty(); }
    bool systemAuthAvailable() const { return m_systemAvailable; }
    QString systemAuthName() const { return m_systemName; }
    bool screenLockDetectable() const { return m_screenLockDetectable; }
    int lockoutRemaining() const;
    bool archiveUnlocked() const { return m_archiveUnlocked; }
    QString message() const { return m_message; }
    bool enforced() const { return m_enforced; }

    /// Turns the app lock on or off. On needs a way to unlock: the system's or a PIN (false: set a PIN first).
    Q_INVOKABLE bool setEnabled(bool on);
    /// Unlocks with the system's prompt.
    Q_INVOKABLE void unlock();
    /// Unlocks with the app PIN (answers with `pinChecked`).
    Q_INVOKABLE void unlockWithPin(const QString &pin);
    /// Stores a new PIN (answers with `pinSaved`). At least 6 digits or characters.
    Q_INVOKABLE void setPin(const QString &pin);
    Q_INVOKABLE void removePin();
    Q_INVOKABLE bool isAcceptablePin(const QString &pin) const;
    Q_INVOKABLE void lockNow();
    /// The Archive asks every time it is opened: the system's prompt, else the PIN (`archivePinRequired`), else setting
    /// up a PIN first (`archivePinSetupRequired`). Recently Deleted shares it; `reason` is shown in the system's prompt
    /// (default: "open the Archive").
    Q_INVOKABLE void authenticateArchive(const QString &reason = {});
    Q_INVOKABLE void unlockArchiveWithPin(const QString &pin);
    Q_INVOKABLE void relockArchive();
    // Guest mode (delight-a): the owner's confirmation with the same means and lock-out as the app lock.
    /// Checks the app PIN (with the lock-out after wrong tries); `done(ok)` runs on the GUI thread.
    void checkOwnerPin(const QString &pin, std::function<void(bool)> done) { verifyPin(pin, std::move(done)); }

Q_SIGNALS:
    void settingsChanged();
    void lockedChanged();
    void authenticatingChanged();
    void pinChanged();
    void systemChanged();
    void lockoutChanged();
    void archiveChanged();
    void messageChanged();
    void pinChecked(bool ok);
    void pinSaved(bool ok);
    void archivePinRequired();
    void archivePinSetupRequired();

private:
    explicit AppLockController(QObject *parent = nullptr);
    void applicationStateChanged(Qt::ApplicationState state);
    void setAuthenticating(bool value);
    void setMessage(const QString &message);
    void setLocked(bool before);
    void verifyPin(const QString &pin, std::function<void(bool)> done);
    /// Stores the wrong tries and the lock-out next to the PIN's hash (keychain).
    void saveAttempts();
    void saveSettings();
    bool systemUsable() const;

    domain::AppLockState m_state;
    bool m_lockOnScreenLock = true;
    bool m_hideNotificationContent = false;
    bool m_authenticating = false;
    bool m_systemAvailable = false;
    bool m_enforced = false; // server-verify: policy enforce_passcode_lock
    QString m_systemName;
    bool m_screenLockDetectable = false;
    QString m_pinHash;
    int m_failures = 0;
    bool m_pinCheckRunning = false;
    double m_lockedUntil = 0;
    bool m_archiveUnlocked = false;
    bool m_away = false;
    QString m_message;
    QTimer m_lockoutTimer;
};

} // namespace ncp::ui
