// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AppModel.h"
#include "Diagnostics.h"
#include "Secrets.h"

#include "net/Login.h"
#include "store/DesktopClient.h" // server-verify
#include "store/Sqlite.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

Q_LOGGING_CATEGORY(lcApp, "ncp.app")

using namespace Qt::StringLiterals;

namespace ncp::core {

AppModel::AppModel(QObject *parent)
    : QObject(parent)
    , m_desktop(detectDesktop())
{
    // core-finish: policies and the redacted diagnostics log (SPEC §5.1.9, §4.5).
    m_policy = Policy::load();
    Diagnostics::install(dataRoot() + u"/logs"_s, m_policy.disableLog);
    connect(this, &AppModel::accountsChanged, this, [this] {
        QStringList secrets;
        for (const auto &account : std::as_const(m_accounts))
            secrets << account.userId << account.loginName << account.displayName << account.host();
        Diagnostics::setSecrets(secrets);
    });
    net::TrustStore::instance().setStoragePath(dataRoot() + u"/trusted-certificates.json"_s);
    // Quitting ends every request a worker thread still waits for (notifications, label sync, Insights, the update
    // check, …): the application object waits for the global thread pool when it is destroyed, and a server that does
    // not answer kept the process alive for minutes.
    if (auto *application = QCoreApplication::instance())
        connect(application, &QCoreApplication::aboutToQuit, this, [] { net::HttpClient::beginShutdown(); });
    loadAccounts();
    Q_EMIT accountsChanged();
}

AppModel::~AppModel()
{
    if (m_session) {
        m_session->shutdown();
        delete m_session;
    }
}

QString AppModel::dataRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

QString AppModel::cacheRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
}

QString AppModel::platform() const
{
#if defined(Q_OS_WIN)
    return u"windows"_s;
#elif defined(Q_OS_MACOS)
    return u"macos"_s;
#else
    return u"linux"_s;
#endif
}

QString AppModel::detectDesktop() const
{
    const auto forced = qEnvironmentVariable("NCP_LOOK");
    if (!forced.isEmpty())
        return forced;
#if defined(Q_OS_WIN)
    return u"windows"_s;
#elif defined(Q_OS_MACOS)
    return u"macos"_s;
#else
    const auto current = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    if (current.contains(u"kde") || qEnvironmentVariableIsSet("KDE_FULL_SESSION"))
        return u"kde"_s;
    return u"gnome"_s;
#endif
}

QString AppModel::version() const
{
    return QStringLiteral(NCP_VERSION);
}

QVariantList AppModel::accountList() const
{
    QVariantList list;
    for (const auto &account : m_accounts) {
        list.append(QVariantMap{{u"id"_s, account.id()},
                                {u"displayName"_s, account.displayName.isEmpty() ? account.userId : account.displayName},
                                {u"userId"_s, account.userId},
                                {u"host"_s, account.host()},
                                {u"signedOut"_s, account.signedOut},
                                {u"current"_s, m_session && m_session->accountId() == account.id()},
                                // share-offline: deep links name accounts by server and user (SPEC §4.8).
                                {u"serverUrl"_s, account.serverUrl},
                                {u"loginName"_s, account.loginName}});
    }
    return list;
}

void AppModel::loadAccounts()
{
    QFile file(dataRoot() + u"/accounts.json"_s);
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array())
        m_accounts.append(Account::fromJson(value.toObject()));
}

void AppModel::saveAccounts()
{
    QJsonArray array;
    for (const auto &account : m_accounts)
        array.append(account.toJson());
    QDir().mkpath(dataRoot());
    QSaveFile file(dataRoot() + u"/accounts.json"_s);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(array).toJson());
        file.commit();
    }
    Q_EMIT accountsChanged();
}

// "http://host:port" of a server: what the user's consent to an unencrypted connection is for.
static QString origin(const QUrl &url)
{
    const auto scheme = url.scheme().toLower();
    return scheme + u"://"_s + url.host().toLower() + u':' + QString::number(url.port(scheme == u"http" ? 80 : 443));
}

// The account id holds "//" (its server URL), which QSettings reads as groups: the key is hex.
static QString welcomeKey(const QString &accountId)
{
    return u"welcome/"_s + QString::fromLatin1(accountId.toUtf8().toHex());
}

bool AppModel::takeWelcome(const QString &accountId)
{
    QSettings settings;
    if (!settings.value(welcomeKey(accountId)).toBool())
        return false;
    settings.remove(welcomeKey(accountId));
    return true;
}

void AppModel::restore()
{
#if !defined(NDEBUG) || defined(NCP_DEV_OVERRIDES)
    // Debug builds, and release builds with the development overrides (CI's test builds; never a release package,
    // those are built with NCP_DEV_OVERRIDES=OFF), sign in without a browser (screenshots, UI tests; SPEC §8).
    const auto debugLogin = qEnvironmentVariable("PHOTOS_DEBUG_LOGIN");
    if (!debugLogin.isEmpty()) {
        qCInfo(lcApp) << "debug login";
        if (const auto credentials = net::Login::parseLoginUrl(debugLogin)) {
            m_debugLogin = true;
            m_acceptedInsecureOrigin = origin(credentials->serverUrl);
            finishLogin(*credentials, credentials->serverUrl);
            return;
        }
    }
#endif
    const QString last = QSettings().value(u"currentAccount"_s).toString();
    for (const auto &account : m_accounts) {
        if (account.id() == last || last.isEmpty()) {
            if (const auto password = Secrets::read(account.id())) {
                open(account, *password);
                return;
            }
        }
    }
    for (const auto &account : m_accounts) {
        if (const auto password = Secrets::read(account.id())) {
            open(account, *password);
            return;
        }
    }
}

void AppModel::open(const Account &account, const QString &password)
{
    if (m_session) {
        m_session->shutdown();
        m_session->deleteLater();
        m_session = nullptr;
    }
    try {
        m_session = new Session(account, password, dataRoot() + u"/accounts/"_s + account.folderName(),
                                cacheRoot() + u'/' + account.folderName(), this);
    } catch (const store::SqlError &error) {
        qCWarning(lcApp) << "cannot open the account's database:" << error.message();
        Q_EMIT message(tr("The library of this account could not be opened: %1").arg(error.message()));
        return;
    }
    connect(m_session, &Session::unauthorized, this, [this] {
        if (!m_session)
            return;
        const auto connection = m_session->connection();
        const QString id = m_session->accountId();
        // A real 401: check for a remote wipe before marking the account signed out (SPEC §5.1.6).
        auto future = QtConcurrent::run([connection]() -> int {
            try {
                net::Login::profile(connection);
                return 0; // a transient 401
            } catch (const net::NetworkError &error) {
                if (error.kind() != net::NetworkError::Kind::Unauthorized)
                    return 0;
            }
            try {
                if (net::Login::remoteWipeRequested(connection))
                    return 2;
            } catch (const net::NetworkError &) {
            }
            return 1;
        });
        future.then(this, [this, id, connection](int result) {
            if (result == 2) {
                // server-verify: wipe first, then confirm (SPEC §5.1.6); the confirmation deletes the app password.
                removeAccount(id, false);
                QThreadPool::globalInstance()->start([connection] {
                    try {
                        net::Login::confirmRemoteWipe(connection);
                    } catch (const net::NetworkError &) {
                    }
                });
                Q_EMIT message(tr("This account was removed from this computer at the request of its server."));
            } else if (result == 1 && m_session && m_session->accountId() == id) {
                m_session->markSignedOut();
                for (auto &account : m_accounts) {
                    if (account.id() == id)
                        account.signedOut = true;
                }
                saveAccounts();
            }
        });
    });
    QSettings().setValue(u"currentAccount"_s, account.id());
    // win-shell: a photo opened in the local viewer at start shows before the first sync (SPEC-2026-11-27 §8.5).
    if (m_sessionStartDelay > 0) {
        QTimer::singleShot(m_sessionStartDelay, m_session, &Session::start);
        m_sessionStartDelay = 0;
    } else {
        m_session->start();
    }
    Q_EMIT sessionChanged();
    Q_EMIT accountsChanged();
}

void AppModel::setLogin(LoginState state, const QString &error)
{
    m_loginState = state;
    m_loginError = error;
    Q_EMIT loginChanged();
}

void AppModel::startLogin(const QString &address)
{
    const auto url = net::Login::normalizeServerAddress(address);
    if (!url) {
        setLogin(LoginFailed, tr("Enter the address of your Nextcloud, for example cloud.example.com."));
        return;
    }
    // core-finish: the organisation's server only (policy serverUrl).
    if (!m_policy.allowsServer(*url)) {
        setLogin(LoginFailed, tr("Your organisation only allows logging in to %1.").arg(m_policy.serverUrl));
        return;
    }
    m_loginAddress = address;
    m_loginUrl.clear();
    m_insecureServer.clear();
    m_pendingLink.reset();
    m_pendingLinkInfo.clear();
    // An http address is used only after the user accepted the unencrypted connection (password and photos in clear).
    if (net::Login::needsInsecureConsent(*url) && origin(*url) != m_acceptedInsecureOrigin) {
        m_insecureServer = url->toString(QUrl::RemoveUserInfo);
        setLogin(LoginInsecure);
        return;
    }
    m_loginCancel = std::make_shared<net::CancelToken>();
    setLogin(LoginChecking);
    const auto cancel = m_loginCancel;
    const QUrl typed = *url;
    struct Result
    {
        std::optional<net::Login::Flow> flow;
        QString error;
        QSslCertificate certificate;
        QString host;
    };
    auto future = QtConcurrent::run([typed, cancel]() -> Result {
        try {
            net::Login::status(typed, cancel);
            Result result;
            result.flow = net::Login::startFlow(typed);
            return result;
        } catch (const net::NetworkError &error) {
            Result result;
            result.error = error.description();
            result.certificate = error.certificate;
            result.host = error.host;
            return result;
        }
    });
    future.then(this, [this, typed, cancel](const Result &result) {
        if (cancel->isCancelled())
            return;
        if (!result.flow) {
            if (!result.certificate.isNull()) {
                m_certificate = result.certificate;
                m_certificateHost = result.host;
                const auto fingerprint = [](const QSslCertificate &certificate) {
                    return QString::fromLatin1(certificate.digest(QCryptographicHash::Sha256).toHex(':').toUpper());
                };
                m_pendingCertificate = {
                    {u"host"_s, result.host},
                    {u"subject"_s, result.certificate.subjectDisplayName()},
                    {u"issuer"_s, result.certificate.issuerDisplayName()},
                    {u"expires"_s, QLocale().toString(result.certificate.expiryDate(), QLocale::LongFormat)},
                    {u"fingerprint"_s, fingerprint(result.certificate)},
                };
                // SPEC §5.1.4: a host whose certificate the user trusted before now presents another one — which is
                // what an attacker in the middle looks like. Both fingerprints are shown, with a stronger warning.
                if (const auto previous = net::TrustStore::instance().trustedCertificate(result.host);
                    previous && *previous != result.certificate) {
                    m_pendingCertificate.insert(u"changed"_s, true);
                    m_pendingCertificate.insert(u"previousFingerprint"_s, fingerprint(*previous));
                    m_pendingCertificate.insert(u"previousExpires"_s,
                                                QLocale().toString(previous->expiryDate(), QLocale::LongFormat));
                }
                setLogin(LoginCertificate, result.error);
            } else {
                setLogin(LoginFailed, result.error);
            }
            return;
        }
        m_loginUrl = result.flow->loginUrl.toString();
        // core-finish: the organisation's user name is proposed on the login page (policy username).
        if (!m_policy.username.isEmpty()) {
            QUrl login(m_loginUrl);
            QUrlQuery query(login);
            query.addQueryItem(u"user"_s, m_policy.username);
            login.setQuery(query);
            m_loginUrl = login.toString();
        }
        setLogin(LoginWaiting);
        QDesktopServices::openUrl(result.flow->loginUrl);
        const auto flow = *result.flow;
        auto wait = QtConcurrent::run([flow, cancel]() -> std::pair<std::optional<net::Credentials>, QString> {
            try {
                return {net::Login::waitForGrant(flow, cancel), {}};
            } catch (const net::NetworkError &error) {
                return {std::nullopt, error.description()};
            }
        });
        wait.then(this, [this, typed, cancel](const std::pair<std::optional<net::Credentials>, QString> &granted) {
            if (cancel->isCancelled())
                return;
            if (!granted.first) {
                setLogin(LoginFailed, granted.second);
                return;
            }
            finishLogin(*granted.first, typed);
        });
    });
}

bool AppModel::refusesSecondAccount(const QUrl &serverUrl) const
{
    if (!m_policy.disableMultiaccount)
        return false;
    for (const auto &existing : std::as_const(m_accounts)) {
        if (!existing.serverUrl.isEmpty() &&
            QUrl(existing.serverUrl).host().compare(serverUrl.host(), Qt::CaseInsensitive) != 0)
            return true;
    }
    return false;
}

void AppModel::finishLogin(const net::Credentials &credentials, const QUrl &typed)
{
    qCInfo(lcApp) << "finishing login at" << credentials.serverUrl;
    net::Credentials secured = credentials;
    if (credentials.serverUrl.host().toLower() == typed.host().toLower())
        secured.serverUrl =
            net::ServerConnection::normalized(net::Login::keepingEncryption(credentials.serverUrl, typed));
    // core-finish: policies refuse other servers (also from login links) and second accounts.
    if (!m_policy.allowsServer(secured.serverUrl)) {
        setLogin(LoginFailed, tr("Your organisation only allows logging in to %1.").arg(m_policy.serverUrl));
        return;
    }
    if (refusesSecondAccount(secured.serverUrl)) {
        setLogin(LoginFailed, tr("Your organisation allows only one account in this app."));
        return;
    }
    // The server named an http address the user did not accept (it answered for another host than the one typed).
    if (net::Login::needsInsecureConsent(secured.serverUrl) && origin(secured.serverUrl) != m_acceptedInsecureOrigin) {
        setLogin(LoginFailed, tr("The server answered with an unencrypted address (%1). Log in with this address to "
                                 "confirm that you want to use it.")
                                  .arg(secured.serverUrl.toString(QUrl::RemoveUserInfo)));
        return;
    }
    setLogin(LoginFinishing);
    auto future = QtConcurrent::run([secured]() -> std::pair<std::optional<net::Login::Profile>, QString> {
        try {
            const net::ServerConnection connection(secured.serverUrl, secured.loginName, secured.loginName,
                                                   secured.appPassword);
            return {net::Login::profile(connection), {}};
        } catch (const net::NetworkError &error) {
            return {std::nullopt, error.description()};
        }
    });
    future.then(this, [this, secured](const std::pair<std::optional<net::Login::Profile>, QString> &result) {
        if (!result.first) {
            qCWarning(lcApp) << "login failed:" << result.second;
            setLogin(LoginFailed, result.second);
            return;
        }
        qCInfo(lcApp) << "logged in as" << result.first->id;
        Account account;
        account.serverUrl = secured.serverUrl.toString();
        account.userId = result.first->id.isEmpty() ? secured.loginName : result.first->id;
        account.loginName = secured.loginName;
        account.displayName = result.first->displayName;
        // core-finish: one account only (policy disable_multiaccount); logging in again to it is fine. Checked before
        // the password reaches the keychain.
        if (m_policy.disableMultiaccount) {
            for (const auto &existing : std::as_const(m_accounts)) {
                if (existing.id() != account.id()) {
                    setLogin(LoginFailed, tr("Your organisation allows only one account in this app."));
                    return;
                }
            }
        }
        QString error;
        if (!Secrets::write(account.id(), secured.appPassword, &error)) {
            setLogin(LoginFailed, tr("The password could not be stored in the system's keychain: %1").arg(error));
            return;
        }
        bool replaced = false;
        for (auto &existing : m_accounts) {
            if (existing.id() == account.id()) {
                existing = account;
                replaced = true;
            }
        }
        if (!replaced)
            m_accounts.append(account);
        // A new account gets the welcome once (WelcomeDialog.qml reads and clears `welcome/<account>`).
        if (!replaced && !m_debugLogin)
            QSettings().setValue(welcomeKey(account.id()), true);
        saveAccounts();
        m_acceptedInsecureOrigin.clear();
        setLogin(LoginIdle);
        open(account, secured.appPassword);
        Q_EMIT loginSucceeded();
    });
}

void AppModel::cancelLogin()
{
    if (m_loginCancel)
        m_loginCancel->cancel();
    m_loginUrl.clear();
    m_insecureServer.clear();
    m_acceptedInsecureOrigin.clear();
    m_pendingLink.reset();
    m_pendingLinkInfo.clear();
    setLogin(LoginIdle);
}

void AppModel::openLoginUrl()
{
    // startFlow accepted only https (or the accepted http server's own scheme); checked again before the browser.
    const QUrl url(m_loginUrl);
    if (!m_loginUrl.isEmpty() && (url.scheme() == u"https" || url.scheme() == u"http") && !url.host().isEmpty())
        QDesktopServices::openUrl(url);
}

void AppModel::acceptInsecureServer()
{
    if (m_loginState != LoginInsecure || m_insecureServer.isEmpty())
        return;
    m_acceptedInsecureOrigin = origin(QUrl(m_insecureServer));
    m_insecureServer.clear();
    startLogin(m_loginAddress);
}

void AppModel::copyLoginUrl()
{
    copyText(m_loginUrl);
}

bool AppModel::loginWithLink(const QString &text)
{
    bool onetime = false;
    const auto credentials = net::Login::parseLoginUrl(text, &onetime);
    if (!credentials)
        return false;
    if (m_isLocked && m_isLocked()) {
        Q_EMIT message(tr("Unlock Nextcloud Photos before using a login link."));
        return true;
    }
    // Policies first: nothing goes to a server the organisation does not allow (not even status.php).
    if (!m_policy.allowsServer(credentials->serverUrl)) {
        setLogin(LoginFailed, tr("Your organisation only allows logging in to %1.").arg(m_policy.serverUrl));
        Q_EMIT message(m_loginError);
        return true;
    }
    if (refusesSecondAccount(credentials->serverUrl)) {
        setLogin(LoginFailed, tr("Your organisation allows only one account in this app."));
        Q_EMIT message(m_loginError);
        return true;
    }
    if (m_loginCancel)
        m_loginCancel->cancel();
    // SPEC §5.1: the server and the user are shown before logging in (LoginLinkDialog.qml).
    m_pendingLink = *credentials;
    m_pendingLinkOnetime = onetime;
    m_pendingLinkInfo = {{u"server"_s, credentials->serverUrl.toString(QUrl::RemoveUserInfo)},
                         {u"host"_s, credentials->serverUrl.host()},
                         {u"user"_s, credentials->loginName},
                         {u"insecure"_s, net::Login::needsInsecureConsent(credentials->serverUrl)}};
    setLogin(LoginConfirmLink);
    return true;
}

void AppModel::confirmLinkLogin()
{
    if (m_loginState != LoginConfirmLink || !m_pendingLink)
        return;
    if (m_isLocked && m_isLocked()) {
        cancelLogin();
        return;
    }
    const net::Credentials credentials = *m_pendingLink;
    const bool onetime = m_pendingLinkOnetime;
    m_pendingLink.reset();
    m_pendingLinkInfo.clear();
    // Confirming a link to an http server accepts its unencrypted connection (the dialog says so).
    if (net::Login::needsInsecureConsent(credentials.serverUrl))
        m_acceptedInsecureOrigin = origin(credentials.serverUrl);
    m_loginCancel = std::make_shared<net::CancelToken>();
    const auto cancel = m_loginCancel;
    setLogin(LoginChecking);
    auto future =
        QtConcurrent::run([credentials, onetime, cancel]() -> std::pair<std::optional<net::Credentials>, QString> {
            try {
                net::Login::status(credentials.serverUrl, cancel);
                return {onetime ? net::Login::exchangeOnetimeToken(credentials) : credentials, {}};
            } catch (const net::NetworkError &error) {
                return {std::nullopt, error.description()};
            }
        });
    future.then(this, [this, cancel](const std::pair<std::optional<net::Credentials>, QString> &result) {
        if (cancel->isCancelled())
            return;
        if (!result.first) {
            setLogin(LoginFailed, result.second);
            return;
        }
        finishLogin(*result.first, result.first->serverUrl);
    });
}

void AppModel::trustPendingCertificate()
{
    if (m_certificate.isNull())
        return;
    net::TrustStore::instance().trust(m_certificateHost, m_certificate);
    m_certificate = QSslCertificate();
    m_pendingCertificate.clear();
    startLogin(m_loginAddress);
}

void AppModel::switchAccount(const QString &accountId)
{
    for (const auto &account : m_accounts) {
        if (account.id() != accountId)
            continue;
        if (const auto password = Secrets::read(account.id()))
            open(account, *password);
        return;
    }
}

void AppModel::removeAccount(const QString &accountId, bool revoke)
{
    std::optional<Account> removed;
    for (qsizetype i = 0; i < m_accounts.size(); ++i) {
        if (m_accounts[i].id() == accountId) {
            removed = m_accounts.takeAt(i);
            break;
        }
    }
    if (!removed)
        return;
    Q_EMIT accountRemoving(accountId);
    const auto password = Secrets::read(accountId);
    if (m_session && m_session->accountId() == accountId) {
        m_session->shutdown();
        delete m_session;
        m_session = nullptr;
        Q_EMIT sessionChanged();
    }
    // Revoke the app password on the server, then delete everything local (SPEC §5.1.7).
    if (password && revoke) {
        const net::ServerConnection connection(QUrl(removed->serverUrl), removed->userId, removed->loginName, *password);
        QThreadPool::globalInstance()->start([connection] {
            try {
                net::Login::revokeAppPassword(connection);
            } catch (const net::NetworkError &) {
            }
        });
    }
    Secrets::remove(accountId);
    // The certificate the user trusted for this host goes with its last account (SPEC §5.1.4).
    const QString host = QUrl(removed->serverUrl).host();
    const bool hostInUse = std::any_of(m_accounts.cbegin(), m_accounts.cend(), [&host](const Account &account) {
        return QUrl(account.serverUrl).host().compare(host, Qt::CaseInsensitive) == 0;
    });
    if (!host.isEmpty() && !hostInUse)
        net::TrustStore::instance().forget(host);
    QDir(dataRoot() + u"/accounts/"_s + removed->folderName()).removeRecursively();
    QDir(cacheRoot() + u'/' + removed->folderName()).removeRecursively();
    saveAccounts();
    if (!m_session && !m_accounts.isEmpty())
        switchAccount(m_accounts.first().id());
}

QVariantList AppModel::desktopClientAccounts() const
{
    // The Nextcloud desktop client's configuration (SPEC §5.6), read only (server-verify: one path for all its readers).
    QVariantList result;
    for (const auto &account : store::DesktopClient::readConfig(store::DesktopClient::defaultConfigPath())) {
        if (account.serverUrl.isEmpty())
            continue;
        result.append(QVariantMap{{u"server"_s, account.serverUrl},
                                  {u"user"_s, account.userId},
                                  {u"displayName"_s, account.displayName}});
    }
    return result;
}

void AppModel::copyText(const QString &text)
{
    QGuiApplication::clipboard()->setText(text);
}

void AppModel::openUrl(const QString &url)
{
    QDesktopServices::openUrl(QUrl(url));
}

void AppModel::openFolder(const QString &path)
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

QString AppModel::formatBytes(double bytes) const
{
    return QLocale().formattedDataSize(qint64(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

QString AppModel::formatDate(double unixSeconds, bool withTime) const
{
    const auto dt = QDateTime::fromSecsSinceEpoch(qint64(unixSeconds));
    const QLocale locale;
    const QString date = locale.toString(dt.date(), QLocale::LongFormat);
    // viewer: the long date and the short time, composed: the locale's long date-time format ends in the zone ("+0100",
    // "MEZ", "Central European Standard Time" depending on the platform), which says nothing in a photo's date.
    return withTime ? date + u' ' + locale.toString(dt.time(), QLocale::ShortFormat) : date;
}

QString AppModel::formatDuration(double seconds) const
{
    const int s = int(std::round(seconds));
    if (s >= 3600)
        return u"%1:%2:%3"_s.arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
    return u"%1:%2"_s.arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

} // namespace ncp::core
