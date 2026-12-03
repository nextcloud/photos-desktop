// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The composition root (SPEC §4.1 `core`): accounts, the session of the account shown, login (Login Flow v2 in the
// default browser, pasted login links, accounts of the desktop client), platform facts for the UI.
// Ported in spirit from photos-apple: PhotosCore/AppModel.swift.

#pragma once

#include "Policy.h"
#include "Session.h"
#include "net/Login.h"

#include <QObject>
#include <QPointer>
#include <QSslCertificate>
#include <QVariant>

namespace ncp::core {

class AppModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(ncp::core::Session *session READ session NOTIFY sessionChanged)
    Q_PROPERTY(bool hasAccount READ hasAccount NOTIFY accountsChanged)
    Q_PROPERTY(QVariantList accounts READ accountList NOTIFY accountsChanged)
    Q_PROPERTY(int loginState READ loginState NOTIFY loginChanged)
    Q_PROPERTY(QString loginError READ loginError NOTIFY loginChanged)
    Q_PROPERTY(QString loginUrl READ loginUrl NOTIFY loginChanged)
    Q_PROPERTY(QVariantMap pendingCertificate READ pendingCertificate NOTIFY loginChanged)
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(QString desktop READ desktop CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QVariantList desktopClientAccounts READ desktopClientAccounts CONSTANT)
    // core-finish: policies (SPEC §5.1.8)
    Q_PROPERTY(QVariantMap policy READ policyMap CONSTANT)
    Q_PROPERTY(bool canAddAccount READ canAddAccount NOTIFY accountsChanged)

public:
    enum LoginState { LoginIdle, LoginChecking, LoginWaiting, LoginFinishing, LoginFailed, LoginCertificate };
    Q_ENUM(LoginState)

    explicit AppModel(QObject *parent = nullptr);
    ~AppModel() override;

    Session *session() const { return m_session; }
    bool hasAccount() const { return !m_accounts.isEmpty(); }
    QVariantList accountList() const;
    int loginState() const { return m_loginState; }
    QString loginError() const { return m_loginError; }
    QString loginUrl() const { return m_loginUrl; }
    QVariantMap pendingCertificate() const { return m_pendingCertificate; }
    /// "windows", "linux" or "macos".
    QString platform() const;
    /// The look: "windows", "kde", "gnome" or "macos" (SPEC §6.2).
    QString desktop() const { return m_desktop; }
    QString version() const;
    QVariantList desktopClientAccounts() const;

    /// Restores the accounts and opens the last shown one. Uses PHOTOS_DEBUG_LOGIN in debug builds.
    void restore();
    /// win-shell: the next account opened starts syncing only after `ms` (a photo opened at start shows first, SPEC §8.5).
    void deferSessionStart(int ms) { m_sessionStartDelay = ms; }

    /// Whether the account was just added and has not had its welcome yet; clears it (WelcomeDialog.qml).
    Q_INVOKABLE bool takeWelcome(const QString &accountId);
    Q_INVOKABLE void startLogin(const QString &address);
    Q_INVOKABLE void cancelLogin();
    Q_INVOKABLE void openLoginUrl();
    Q_INVOKABLE void copyLoginUrl();
    Q_INVOKABLE bool loginWithLink(const QString &text);
    Q_INVOKABLE void trustPendingCertificate();
    Q_INVOKABLE void switchAccount(const QString &accountId);
    /// Removes the account and everything local; `revoke` deletes its app password on the server first (not after a
    /// remote wipe: confirming the wipe deletes it).
    Q_INVOKABLE void removeAccount(const QString &accountId, bool revoke = true);
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void openUrl(const QString &url);
    Q_INVOKABLE void openFolder(const QString &path);
    Q_INVOKABLE QUrl fileUrl(const QString &path) const { return QUrl::fromLocalFile(path); }
    Q_INVOKABLE QString formatBytes(double bytes) const;
    Q_INVOKABLE QString formatDate(double unixSeconds, bool withTime = false) const;
    Q_INVOKABLE QString formatDuration(double seconds) const;

    // core-finish: policies (SPEC §5.1.8)
    const Policy &policy() const { return m_policy; }
    QVariantMap policyMap() const { return m_policy.toMap(); }
    /// False when the organisation allows one account only and there is one.
    bool canAddAccount() const { return !m_policy.disableMultiaccount || m_accounts.isEmpty(); }

    static QString dataRoot();
    static QString cacheRoot();

Q_SIGNALS:
    void sessionChanged();
    void accountsChanged();
    /// An account is being removed: emitted before its session closes and its files are deleted. Whatever holds its
    /// database open elsewhere (the upload worker) closes it in the slot.
    void accountRemoving(const QString &accountId);
    void loginChanged();
    void loginSucceeded();
    void message(const QString &text);

private:
    // A debug login (PHOTOS_DEBUG_LOGIN) is a scripted run: no welcome for its account.
    bool m_debugLogin = false;
    void setLogin(LoginState state, const QString &error = {});
    void finishLogin(const net::Credentials &credentials, const QUrl &typed);
    void open(const Account &account, const QString &password);
    void saveAccounts();
    void loadAccounts();
    QString detectDesktop() const;

    QList<Account> m_accounts;
    QPointer<Session> m_session;
    int m_loginState = LoginIdle;
    QString m_loginError;
    QString m_loginUrl;
    QString m_loginAddress;
    QVariantMap m_pendingCertificate;
    QSslCertificate m_certificate;
    QString m_certificateHost;
    net::CancelTokenPtr m_loginCancel;
    QString m_desktop;
    Policy m_policy; // core-finish
    int m_sessionStartDelay = 0; // win-shell
};

} // namespace ncp::core
