// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// `Updates` in QML (SPEC §8.10): MSI and AppImage builds check the update feed daily. The feed is Nextcloud's signed
// JSON (URL from the policy `update_url` or `NCP_UPDATE_FEED_URL` at configure time, key `NCP_UPDATE_PUBLIC_KEY`),
// otherwise GitHub's latest release of nextcloud/photos-desktop with its signed manifest (`update.json` and
// `update.json.sig`, attached by the release workflow). Fails closed: with a key built in every feed must carry a
// valid Ed25519 signature; without a key the app only announces a newer version and opens the release page, it never
// downloads. MSI: download (SHA-256 from the signed feed, checked again right before msiexec starts) and start the
// installer, never while uploads or a backup run. AppImage: a note where to get the new image. MSIX (Store), Flatpak
// (Flathub) and distribution packages are updated by their stores and never check. `NCP_UPDATE_URL` (a local test
// feed) is only read by development and test builds (`NCP_UPDATE_TESTING`), and the policy's URL still wins.

#pragma once

#include "UpdateLogic.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace ncp::core {

class Updates : public QObject
{
    Q_OBJECT
    /// Whether this package checks for updates itself (MSI, AppImage) and the policy allows it.
    Q_PROPERTY(bool supported READ supported CONSTANT)
    /// "msi", "msix", "appimage", "flatpak", "portable", "system", "development".
    Q_PROPERTY(QString packageKind READ packageKind CONSTANT)
    /// How this copy is updated, as a sentence for Settings › About.
    Q_PROPERTY(QString packageText READ packageText CONSTANT)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    /// "idle", "checking", "current", "available", "downloading", "waiting" (for transfers), "installing", "failed".
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString availableVersion READ availableVersion NOTIFY changed)
    Q_PROPERTY(QString releasePage READ releasePage NOTIFY changed)
    /// MSI: the new installer can be downloaded and started from the app.
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)
    /// A newer version is known but has to be downloaded from the release page (AppImage, or a build without the
    /// update signing key, whose offers are never downloaded by the app).
    Q_PROPERTY(bool manualDownload READ manualDownload NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    /// The state as one line ("Nextcloud Photos is up to date.", "Version 0.2.0 is available.", errors).
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    /// AppImage: how to update.
    Q_PROPERTY(QString instructions READ instructions NOTIFY changed)
    Q_PROPERTY(QString lastCheckText READ lastCheckText NOTIFY changed)

public:
    explicit Updates(QObject *parent = nullptr);
    ~Updates() override;

    /// Called before the installer starts; true while uploads, a backup or a device import run (set by main).
    void setTransfersRunning(std::function<bool()> check) { m_transfersRunning = std::move(check); }
    /// Starts the daily schedule (first look a minute after start).
    void start();

    bool supported() const { return m_supported; }
    QString packageKind() const { return updates::packageKey(m_kind); }
    QString packageText() const;
    QString currentVersion() const;
    QString state() const { return m_state; }
    QString availableVersion() const { return m_offer.version; }
    QString releasePage() const;
    bool canInstall() const;
    bool manualDownload() const;
    double progress() const { return m_progress; }
    QString statusText() const;
    QString instructions() const;
    QString lastCheckText() const;

    Q_INVOKABLE void checkNow();
    /// MSI: downloads the installer, checks it, and starts it once no transfers run (the app quits for it).
    Q_INVOKABLE void downloadAndInstall();
    Q_INVOKABLE void openReleasePage() const;

    /// The package this process runs from (OS calls; overridable with `NCP_PACKAGE_KIND` for development).
    static updates::PackageKind detect(bool *perMachine = nullptr);
    /// Whether this build carries the update signing key (`NCP_UPDATE_PUBLIC_KEY`); without it nothing is installed.
    static bool haveSigningKey();
    /// Whether `file` (open for reading, read from its start) has `size` bytes (unless 0) and this SHA-256.
    static bool contentMatches(QIODevice &file, const QString &sha256, qint64 size);

Q_SIGNALS:
    void changed();
    /// Once per version and run, for the banner in the main window.
    void updateAvailable(const QString &version);

private:
    void checkIfDue();
    void fetchFeed();
    /// GETs `url`; `done` gets the body, failures end the check with an error.
    void fetch(const QUrl &url, const std::function<void(const QByteArray &)> &done, bool github = false);
    /// The signed feed or manifest at `url` with its signature at `signatureUrl` (both fetched when a key is built in).
    void fetchSigned(const QUrl &url, const QUrl &signatureUrl);
    void handleFeed(const QByteArray &body, updates::FeedTrust trust);
    void handleOffer(std::optional<updates::UpdateOffer> offer, updates::FeedTrust trust);
    void releaseInstallerLock();
    void finishDownload();
    void installWhenIdle();
    void fail(const QString &text);
    void setState(const QString &state);
    QString packageArch() const;
    QString assetSuffix() const;

    updates::PackageKind m_kind = updates::PackageKind::Development;
    bool m_perMachine = false;
    bool m_supported = false;
    bool m_disabledByPolicy = false;
    QString m_feedUrl;
    /// The feed comes from `NCP_UPDATE_URL` (development and test builds only).
    bool m_testingOverride = false;
    /// The offer came from a verified feed (or a test build's local feed): it may be downloaded and installed.
    bool m_trusted = false;
    QString m_state = QStringLiteral("idle");
    QString m_error;
    updates::UpdateOffer m_offer;
    QString m_notifiedVersion;
    double m_progress = 0;
    QDateTime m_lastCheck;
    std::function<bool()> m_transfersRunning;
    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<QFile> m_download;
    std::unique_ptr<QCryptographicHash> m_downloadHash;
    QString m_installerPath;
    /// Windows: the installer, held open without write or delete sharing from its last check until the app quits.
    void *m_installerLock = nullptr;
    QTimer m_daily;
    QTimer m_waitForTransfers;
};

} // namespace ncp::core
