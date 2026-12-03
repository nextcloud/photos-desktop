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

#include <functional>
#include <optional>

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
    /// The http server waiting for the user's consent (LoginInsecure).
    Q_PROPERTY(QString insecureServer READ insecureServer NOTIFY loginChanged)
    /// A login link waiting for confirmation (LoginConfirmLink): server, host, user, insecure.
    Q_PROPERTY(QVariantMap pendingLink READ pendingLink NOTIFY loginChanged)
    Q_PROPERTY(QString platform READ platform CONSTANT)
    Q_PROPERTY(QString desktop READ desktop CONSTANT)
    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QVariantList desktopClientAccounts READ desktopClientAccounts CONSTANT)
    // core-finish: policies (SPEC §5.1.9)
    Q_PROPERTY(QVariantMap policy READ policyMap CONSTANT)
    Q_PROPERTY(bool canAddAccount READ canAddAccount NOTIFY accountsChanged)

public:
    enum LoginState {
        LoginIdle,
        LoginChecking,
        LoginWaiting,
        LoginFinishing,
        LoginFailed,
        LoginCertificate,
        /// An http address: the user must accept the unencrypted connection first.
        LoginInsecure,
        /// A login link: its server and user are shown before anything is sent.
        LoginConfirmLink
    };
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
    QString insecureServer() const { return m_insecureServer; }
    QVariantMap pendingLink() const { return m_pendingLinkInfo; }
    /// "windows", "linux" or "macos".
    QString platform() const;
    /// The look: "windows", "kde", "gnome" or "macos" (SPEC §6.3).
    QString desktop() const { return m_desktop; }
    QString version() const;
    QVariantList desktopClientAccounts() const;

    /// Restores the accounts and opens the last shown one. Uses PHOTOS_DEBUG_LOGIN in debug builds.
    void restore();
    /// win-shell: the next account opened starts syncing only after `ms` (a photo opened at start shows first,
    /// SPEC-2026-11-27 §8.5).
    void deferSessionStart(int ms) { m_sessionStartDelay = ms; }
    /// Whether the app lock is locked now (login links are refused then).
    void setLockCheck(std::function<bool()> locked) { m_isLocked = std::move(locked); }

    /// Whether the account was just added and has not had its welcome yet; clears it (WelcomeDialog.qml).
    Q_INVOKABLE bool takeWelcome(const QString &accountId);
    Q_INVOKABLE void startLogin(const QString &address);
    Q_INVOKABLE void cancelLogin();
    Q_INVOKABLE void openLoginUrl();
    Q_INVOKABLE void copyLoginUrl();
    /// Takes a pasted or handed-over login link: checks it against the policy and asks for confirmation
    /// (LoginConfirmLink); nothing goes to the server before `confirmLinkLogin`. False when it is no login link.
    Q_INVOKABLE bool loginWithLink(const QString &text);
    Q_INVOKABLE void confirmLinkLogin();
    /// The user accepts the unencrypted connection to `insecureServer` (for this login).
    Q_INVOKABLE void acceptInsecureServer();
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

    // core-finish: policies (SPEC §5.1.9)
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
    /// The policy `disable_multiaccount` and an account on another server exists (no network needed).
    bool refusesSecondAccount(const QUrl &serverUrl) const;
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
    QString m_insecureServer;
    // The http server ("http://host:port") the user accepted for the login under way.
    QString m_acceptedInsecureOrigin;
    std::optional<net::Credentials> m_pendingLink;
    bool m_pendingLinkOnetime = false;
    QVariantMap m_pendingLinkInfo;
    std::function<bool()> m_isLocked;
    QSslCertificate m_certificate;
    QString m_certificateHost;
    net::CancelTokenPtr m_loginCancel;
    QString m_desktop;
    Policy m_policy; // core-finish
    int m_sessionStartDelay = 0; // win-shell
};

} // namespace ncp::core
