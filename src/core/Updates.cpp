// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Updates.h"

#include "Policy.h"
#include "UpdateSignature.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocale>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrl>

#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
// After windows.h, in a block of its own so that sorting the includes keeps it there.
#include <appmodel.h>
#endif

Q_LOGGING_CATEGORY(lcUpdates, "ncp.updates")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {

#ifndef NCP_UPDATE_FEED_URL
#define NCP_UPDATE_FEED_URL ""
#endif
#ifndef NCP_UPDATE_PUBLIC_KEY
#define NCP_UPDATE_PUBLIC_KEY ""
#endif

#ifdef NCP_DEV_OVERRIDES
/// Development and test builds: `NCP_UPDATE_URL` and plain HTTP to this computer for a local test feed.
constexpr bool testingBuild = true;
#else
constexpr bool testingBuild = false;
#endif

/// GitHub's latest release, until Nextcloud's update server has a feed (§17).
constexpr auto githubLatest = "https://api.github.com/repos/nextcloud/photos-desktop/releases/latest";
constexpr auto releasesPage = "https://github.com/nextcloud/photos-desktop/releases/latest";
constexpr qint64 maximumDownload = qint64(1024) * 1024 * 1024;
constexpr auto lastCheckKey = "updates/lastCheck";

} // namespace

Updates::Updates(QObject *parent)
    : QObject(parent)
{
    m_kind = detect(&m_perMachine);
    const Policy policy = Policy::load();
    m_disabledByPolicy = policy.disableUpdateCheck;
    m_supported = updates::updatesItself(m_kind) && !m_disabledByPolicy;
    // The administrator's URL wins; NCP_UPDATE_URL only counts in development and test builds.
    m_feedUrl = updates::chooseFeedUrl(policy.updateUrl, qEnvironmentVariable("NCP_UPDATE_URL"),
                                       QString::fromUtf8(NCP_UPDATE_FEED_URL), testingBuild, &m_testingOverride);
    if (!haveSigningKey() && m_supported)
        qCWarning(lcUpdates) << "no update signing key built in: newer versions are announced, never downloaded";
    m_lastCheck = QSettings().value(QLatin1StringView(lastCheckKey)).toDateTime();
    qCInfo(lcUpdates) << "package" << updates::packageKey(m_kind) << (m_supported ? "checks for updates" : "is updated elsewhere");

    m_daily.setInterval(60 * 60 * 1000);
    connect(&m_daily, &QTimer::timeout, this, &Updates::checkIfDue);
    m_waitForTransfers.setInterval(15 * 1000);
    connect(&m_waitForTransfers, &QTimer::timeout, this, &Updates::installWhenIdle);
}

Updates::~Updates()
{
    if (m_reply)
        m_reply->abort();
    releaseInstallerLock();
}

bool Updates::haveSigningKey()
{
    // A key that is set but broken still counts: every signature then fails (CMake rejects malformed keys anyway).
    return !QByteArrayLiteral(NCP_UPDATE_PUBLIC_KEY).trimmed().isEmpty();
}

bool Updates::contentMatches(QIODevice &file, const QString &sha256, qint64 size)
{
    if (!file.isOpen() || !file.isReadable() || !file.seek(0) || (size > 0 && file.size() != size))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return false;
    return !sha256.isEmpty() && QString::fromLatin1(hash.result().toHex()) == sha256.toLower();
}

void Updates::start()
{
    if (!m_supported)
        return;
    m_daily.start();
    QTimer::singleShot(60 * 1000, this, &Updates::checkIfDue);
}

updates::PackageKind Updates::detect(bool *perMachine)
{
    const QString forced = qEnvironmentVariable("NCP_PACKAGE_KIND");
    for (const auto kind : {updates::PackageKind::Msi, updates::PackageKind::Msix, updates::PackageKind::Portable,
                            updates::PackageKind::AppImage, updates::PackageKind::Flatpak, updates::PackageKind::System,
                            updates::PackageKind::Development}) {
        if (!forced.isEmpty() && forced == updates::packageKey(kind))
            return kind;
    }
    updates::PackageEnvironment environment;
    environment.appDir = QCoreApplication::applicationDirPath();
#if defined(Q_OS_WIN)
    environment.os = updates::PackageEnvironment::Os::Windows;
    UINT32 length = 0;
    environment.hasPackageIdentity = GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
    // The MSI writes its folder to HKMU (HKCU for per-user installs, HKLM for per-machine ones).
    for (const auto *root : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"}) {
        QSettings registry(QString::fromLatin1(root) + u"\\Software\\Nextcloud GmbH\\Nextcloud Photos"_s, QSettings::NativeFormat);
        const QString dir = registry.value(u"InstallDir"_s).toString();
        if (dir.isEmpty())
            continue;
        environment.msiInstallDir = dir;
        if (updates::detectPackageKind(environment) == updates::PackageKind::Msi) {
            if (perMachine)
                *perMachine = QLatin1StringView(root) == "HKEY_LOCAL_MACHINE"_L1;
            break;
        }
    }
#elif defined(Q_OS_MACOS)
    Q_UNUSED(perMachine)
    environment.os = updates::PackageEnvironment::Os::Mac;
#else
    Q_UNUSED(perMachine)
    environment.os = updates::PackageEnvironment::Os::Linux;
    environment.flatpakInfo = QFileInfo::exists(u"/.flatpak-info"_s);
    environment.appImage = qEnvironmentVariable("APPIMAGE");
#endif
    return updates::detectPackageKind(environment);
}

QString Updates::packageText() const
{
    using updates::PackageKind;
    switch (m_kind) {
    case PackageKind::Msi:
        return m_disabledByPolicy ? tr("Installed with the Windows installer. Your organisation manages updates.")
                                  : tr("Installed with the Windows installer. The app looks for updates once a day; winget can update it too.");
    case PackageKind::Msix:
        return tr("Installed from the Microsoft Store, which keeps it up to date.");
    case PackageKind::Portable:
        return tr("Started from a folder, not installed. Download new versions from the release page.");
    case PackageKind::AppImage:
        return m_disabledByPolicy ? tr("Running as an AppImage. Your organisation manages updates.")
                                  : tr("Running as an AppImage. The app looks for updates once a day.");
    case PackageKind::Flatpak:
        return tr("Installed as a Flatpak. Updates come from Flathub with your other apps.");
    case PackageKind::System:
        return tr("Installed on this system. Updates come with your distribution's packages.");
    case PackageKind::Development:
        return tr("A development build. It does not look for updates.");
    }
    return {};
}

QString Updates::currentVersion() const
{
    return QCoreApplication::applicationVersion();
}

QString Updates::releasePage() const
{
    return m_offer.page.isEmpty() ? QString::fromLatin1(releasesPage) : m_offer.page;
}

bool Updates::canInstall() const
{
#ifdef Q_OS_WIN
    const bool windows = true;
#else
    const bool windows = false;
#endif
    return windows && m_kind == updates::PackageKind::Msi && m_trusted && !m_offer.url.isEmpty() &&
           !m_offer.sha256.isEmpty() && (m_state == u"available" || m_state == u"failed");
}

bool Updates::manualDownload() const
{
    return !m_offer.version.isEmpty() && m_state == u"available" &&
           (m_kind == updates::PackageKind::AppImage || !m_trusted || m_offer.url.isEmpty());
}

QString Updates::statusText() const
{
    if (m_state == u"checking")
        return tr("Looking for updates…");
    if (m_state == u"current")
        return tr("Nextcloud Photos is up to date.");
    if (m_state == u"available" && m_kind == updates::PackageKind::Msi && manualDownload())
        return tr("Version %1 is available. Download it from the release page.").arg(m_offer.version);
    if (m_state == u"available")
        return tr("Version %1 is available.").arg(m_offer.version);
    if (m_state == u"downloading")
        return tr("Downloading version %1… %2 %").arg(m_offer.version).arg(qRound(m_progress * 100));
    if (m_state == u"waiting")
        return tr("Version %1 is ready. It is installed when uploads and the backup have finished.").arg(m_offer.version);
    if (m_state == u"installing")
        return tr("Starting the installer…");
    if (m_state == u"failed")
        return m_error;
    return {};
}

QString Updates::instructions() const
{
    if (m_kind != updates::PackageKind::AppImage || m_offer.version.isEmpty() || m_state != u"available")
        return {};
    return tr("Download the new AppImage from the release page and replace this file with it: %1. AppImageUpdate can also "
              "update it in place.")
        .arg(QDir::toNativeSeparators(qEnvironmentVariable("APPIMAGE")));
}

QString Updates::lastCheckText() const
{
    if (!m_lastCheck.isValid())
        return {};
    return tr("Last checked: %1").arg(QLocale().toString(m_lastCheck.toLocalTime(), QLocale::ShortFormat));
}

QString Updates::packageArch() const
{
    const bool arm = QSysInfo::currentCpuArchitecture().startsWith(u"arm"_s);
    if (m_kind == updates::PackageKind::AppImage)
        return arm ? u"appimage-aarch64"_s : u"appimage-x86_64"_s;
    return arm ? u"msi-arm64"_s : u"msi-x64"_s;
}

QString Updates::assetSuffix() const
{
    const bool arm = QSysInfo::currentCpuArchitecture().startsWith(u"arm"_s);
    if (m_kind == updates::PackageKind::AppImage)
        return arm ? u"-aarch64.AppImage"_s : u"-x86_64.AppImage"_s;
    return arm ? u"-arm64.msi"_s : u"-x64.msi"_s;
}

void Updates::setState(const QString &state)
{
    m_state = state;
    Q_EMIT changed();
}

void Updates::fail(const QString &text)
{
    qCWarning(lcUpdates) << "update failed:" << text;
    m_error = text;
    setState(u"failed"_s);
}

void Updates::checkIfDue()
{
    if (m_state == u"idle" || m_state == u"current" || m_state == u"failed" || m_state == u"available") {
        if (updates::isCheckDue(m_lastCheck, QDateTime::currentDateTimeUtc()))
            checkNow();
    }
}

void Updates::checkNow()
{
    if (!m_supported || m_state == u"checking" || m_state == u"downloading" || m_state == u"waiting" || m_state == u"installing")
        return;
    setState(u"checking"_s);
    fetchFeed();
}

static QNetworkRequest request(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"nextcloud-photos/"_s + QCoreApplication::applicationVersion());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60 * 1000);
    return request;
}

void Updates::fetch(const QUrl &url, const std::function<void(const QByteArray &)> &done, bool github)
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest feedRequest = request(url);
    if (github)
        feedRequest.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply *reply = m_network->get(feedRequest);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, done] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("Could not look for updates: %1").arg(reply->errorString()));
            return;
        }
        done(reply->readAll());
    });
}

void Updates::fetchFeed()
{
    const bool github = m_feedUrl.isEmpty();
    const QUrl url(github ? QString::fromLatin1(githubLatest) : m_feedUrl);
    // HTTPS only; plain HTTP to this computer for a test feed (NCP_UPDATE_URL in development and test builds).
    const bool local = m_testingOverride && updates::isLocalHttp(url.toString());
    if (url.scheme() != u"https" && !local) {
        fail(tr("The update address must use HTTPS."));
        return;
    }
    if (!github) {
        // Nextcloud's feed: the detached signature next to it (`<feed>.sig`, base64).
        QUrl signatureUrl = url;
        signatureUrl.setPath(url.path() + u".sig"_s);
        fetchSigned(url, signatureUrl);
        return;
    }
    fetch(
        url,
        [this](const QByteArray &body) {
            const QJsonObject release = QJsonDocument::fromJson(body).object();
            if (!haveSigningKey()) {
                // Nothing to verify against: the version and the release page only, never a download.
                handleOffer(updates::parseGitHubRelease(release, assetSuffix()), updates::FeedTrust::NotifyOnly);
                return;
            }
            if (!updates::parseGitHubRelease(release, assetSuffix())) {
                handleOffer(std::nullopt, updates::FeedTrust::Reject);
                return;
            }
            // GitHub's answer is not signed; the release's manifest is.
            const QString manifest = updates::githubAssetUrl(release, QString::fromLatin1(updates::manifestName));
            const QString signature =
                updates::githubAssetUrl(release, QString::fromLatin1(updates::manifestSignatureName));
            if (manifest.isEmpty() || signature.isEmpty()) {
                fail(tr("The update information could not be verified."));
                return;
            }
            fetchSigned(QUrl(manifest), QUrl(signature));
        },
        true);
}

void Updates::fetchSigned(const QUrl &url, const QUrl &signatureUrl)
{
    fetch(url, [this, signatureUrl](const QByteArray &body) {
        if (!haveSigningKey()) {
            // No key: a test build's local feed may install (NCP_UPDATE_URL), anything else is only announced.
            handleFeed(body, updates::feedTrust(false, false, m_testingOverride));
            return;
        }
        fetch(signatureUrl, [this, body](const QByteArray &signatureText) {
            const QByteArray key = QByteArray::fromBase64(QByteArrayLiteral(NCP_UPDATE_PUBLIC_KEY).trimmed());
            const QByteArray signature = QByteArray::fromBase64(signatureText.trimmed());
            const bool valid = updates::verifyEd25519(body, signature, key);
            handleFeed(body, updates::feedTrust(true, valid, m_testingOverride));
        });
    });
}

void Updates::handleFeed(const QByteArray &body, updates::FeedTrust trust)
{
    if (trust == updates::FeedTrust::Reject) {
        handleOffer(std::nullopt, trust);
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(body);
    handleOffer(
        updates::parseFeed(document.object(), packageArch(), m_testingOverride && updates::isLocalHttp(m_feedUrl)),
        trust);
}

void Updates::handleOffer(std::optional<updates::UpdateOffer> offer, updates::FeedTrust trust)
{
    if (trust == updates::FeedTrust::Reject) {
        fail(tr("The update information could not be verified."));
        return;
    }
    m_lastCheck = QDateTime::currentDateTimeUtc();
    QSettings().setValue(QLatin1StringView(lastCheckKey), m_lastCheck);
    if (!offer) {
        fail(tr("The update information could not be read."));
        return;
    }
    if (updates::compareVersions(offer->version, currentVersion()) <= 0) {
        m_offer = {};
        m_trusted = false;
        setState(u"current"_s);
        return;
    }
    m_offer = *offer;
    m_trusted = trust == updates::FeedTrust::Install;
    if (!m_trusted) {
        // Unverified: nothing from it is ever downloaded.
        m_offer.url.clear();
        m_offer.sha256.clear();
        m_offer.size = 0;
    }
    qCInfo(lcUpdates) << "update available:" << m_offer.version << (m_trusted ? "(verified)" : "(announcement only)");
    setState(u"available"_s);
    if (m_notifiedVersion != m_offer.version) {
        m_notifiedVersion = m_offer.version;
        Q_EMIT updateAvailable(m_offer.version);
    }
}

void Updates::downloadAndInstall()
{
    if (!canInstall())
        return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/updates"_s;
    QDir().mkpath(dir);
    QString name = QUrl(m_offer.url).fileName();
    if (name.isEmpty() || !name.endsWith(u".msi"_s, Qt::CaseInsensitive))
        name = u"NextcloudPhotos-%1.msi"_s.arg(m_offer.version);
    m_installerPath = dir + u'/' + name;
    m_download = std::make_unique<QFile>(m_installerPath + u".part"_s);
    if (!m_download->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(tr("Could not save the installer: %1").arg(m_download->errorString()));
        return;
    }
    m_downloadHash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    m_progress = 0;
    setState(u"downloading"_s);
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    QNetworkRequest downloadRequest = request(QUrl(m_offer.url));
    downloadRequest.setTransferTimeout(5 * 60 * 1000);
    QNetworkReply *reply = m_network->get(downloadRequest);
    m_reply = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        const QByteArray chunk = reply->readAll();
        m_downloadHash->addData(chunk);
        if (m_download->write(chunk) != chunk.size() || m_download->size() > maximumDownload)
            reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (total <= 0)
            total = m_offer.size;
        if (total > 0) {
            m_progress = std::clamp(double(received) / double(total), 0.0, 1.0);
            Q_EMIT changed();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QByteArray rest = reply->readAll();
        m_downloadHash->addData(rest);
        m_download->write(rest);
        m_download->close();
        if (reply->error() != QNetworkReply::NoError) {
            m_download->remove();
            fail(tr("The download failed: %1").arg(reply->errorString()));
            return;
        }
        finishDownload();
    });
}

void Updates::finishDownload()
{
    const QString actual = QString::fromLatin1(m_downloadHash->result().toHex());
    if (actual != m_offer.sha256 || (m_offer.size > 0 && m_download->size() != m_offer.size)) {
        m_download->remove();
        fail(tr("The downloaded installer is damaged. Try again later."));
        return;
    }
    QFile::remove(m_installerPath);
    if (!m_download->rename(m_installerPath)) {
        fail(tr("Could not save the installer: %1").arg(m_download->errorString()));
        return;
    }
    installWhenIdle();
}

void Updates::releaseInstallerLock()
{
#ifdef Q_OS_WIN
    if (m_installerLock) {
        CloseHandle(static_cast<HANDLE>(m_installerLock));
        m_installerLock = nullptr;
    }
#endif
}

void Updates::installWhenIdle()
{
    // Never while uploads, a backup or an import run (SPEC §2): wait and look again.
    if (m_transfersRunning && m_transfersRunning()) {
        m_waitForTransfers.start();
        if (m_state != u"waiting")
            setState(u"waiting"_s);
        return;
    }
    m_waitForTransfers.stop();
    setState(u"installing"_s);

    // The installer may have waited in the cache for hours: check it again right before msiexec gets it, and (Windows)
    // keep it open without write or delete sharing until the app quits, so it cannot be swapped in between.
    releaseInstallerLock();
#ifdef Q_OS_WIN
    const std::wstring nativePath = QDir::toNativeSeparators(m_installerPath).toStdWString();
    HANDLE lock = CreateFileW(nativePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        QFile::remove(m_installerPath);
        fail(tr("The downloaded installer is damaged. Try again later."));
        return;
    }
    m_installerLock = lock;
    // While held, nobody can write, replace, rename or delete the file; readers (this check, msiexec) still can.
#endif
    QFile check(m_installerPath);
    const bool opened = check.open(QIODevice::ReadOnly);
    const bool intact = opened && contentMatches(check, m_offer.sha256, m_offer.size);
    check.close();
    if (!intact) {
        releaseInstallerLock();
        QFile::remove(m_installerPath);
        fail(tr("The downloaded installer is damaged. Try again later."));
        return;
    }

    // win-verify: the user already chose to install: a progress bar, no questions (the MSI has no dialogs, and a full
    // UI would wait for clicks no one expects), no restart; the log next to the installer for support.
    QStringList arguments{u"/i"_s, QDir::toNativeSeparators(m_installerPath), u"/passive"_s, u"/norestart"_s,
                          u"/l*v"_s, QDir::toNativeSeparators(m_installerPath + u".log"_s)};
    // The same scope as the installed copy, so the major upgrade replaces it.
    if (m_perMachine)
        arguments << u"ALLUSERS=1"_s;
    else
        arguments << u"ALLUSERS=2"_s << u"MSIINSTALLPERUSER=1"_s;
    qCInfo(lcUpdates) << "starting the installer for" << m_offer.version;
    qint64 pid = 0;
    if (!QProcess::startDetached(u"msiexec"_s, arguments, QString(), &pid) || pid <= 0) {
        releaseInstallerLock();
        fail(tr("Could not start the installer."));
        return;
    }
#ifdef Q_OS_WIN
    // Quit only for an installer that is running: msiexec that ends at once (another installation in progress, a
    // package it cannot open) leaves the app as it is, with the error.
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, DWORD(pid));
    QTimer::singleShot(1000, this, [this, process] {
        DWORD code = STILL_ACTIVE;
        if (process) {
            if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0 && !GetExitCodeProcess(process, &code))
                code = DWORD(-1);
            CloseHandle(process);
        }
        if (code != STILL_ACTIVE && code != 0) {
            releaseInstallerLock();
            fail(tr("The installer did not start (error %1).").arg(code));
            return;
        }
        // The installer replaces the running files; quit so it does not have to ask.
        QCoreApplication::quit();
    });
#else
    // The installer replaces the running files; quit so it does not have to ask.
    QTimer::singleShot(500, qApp, &QCoreApplication::quit);
#endif
}

void Updates::openReleasePage() const
{
    QDesktopServices::openUrl(QUrl(releasePage()));
}

} // namespace ncp::core
