// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The pure parts of the updater (SPEC §8.10): version comparison, which package this copy of the app came from, and
// reading the update feed (Nextcloud's signed feed, §17) or GitHub's "latest release" answer. No network, no OS calls.

#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QString>

#include <optional>

namespace ncp::core::updates {

/// SemVer 2.0 precedence: -1 when `a` is older than `b`, 0 when equal, 1 when newer. A leading "v" is ignored, missing
/// minor/patch numbers count as 0, build metadata (+…) is ignored, a pre-release (1.0.0-beta.2) is older than its
/// release. Unparsable input compares as older than anything parsable.
int compareVersions(const QString &a, const QString &b);

/// Where this copy of the app came from. Only MSI and AppImage update themselves; MSIX updates come from the Store,
/// Flatpak from Flathub, distribution packages from the distribution.
enum class PackageKind {
    Development, ///< macOS or a build tree
    Msi,
    Msix,
    Portable,    ///< a Windows folder (the CI zip), not installed
    AppImage,
    Flatpak,
    System,      ///< Linux, installed by `cmake --install` or a distribution package
};

/// What the package detection looks at; filled from the running system by `Updates`, by hand in tests.
struct PackageEnvironment
{
    enum class Os { Windows, Linux, Mac };
    Os os = Os::Linux;
    /// Windows: `GetCurrentPackageFullName` succeeded (the app runs with MSIX package identity).
    bool hasPackageIdentity = false;
    /// Windows: the folder the MSI wrote to `Software\Nextcloud GmbH\Nextcloud Photos\InstallDir` (HKCU or HKLM).
    QString msiInstallDir;
    /// The folder of the running executable.
    QString appDir;
    /// Linux: `/.flatpak-info` exists.
    bool flatpakInfo = false;
    /// Linux: `$APPIMAGE`, set by the AppImage runtime to the image's path.
    QString appImage;
};

PackageKind detectPackageKind(const PackageEnvironment &environment);
/// Whether the app checks for updates itself (MSI and AppImage).
bool updatesItself(PackageKind kind);
/// A short name for logs and the feed ("msi", "msix", "appimage", "flatpak", "portable", "system", "development").
QString packageKey(PackageKind kind);

/// The release the feed offers for this package and architecture.
struct UpdateOffer
{
    QString version;
    /// The release's web page (notes; where AppImage users download).
    QString page;
    /// The installer or AppImage; empty when the release has none for this package.
    QString url;
    /// Lower-case hex SHA-256 of the download (may be empty for the GitHub fallback without digests).
    QString sha256;
    qint64 size = 0;
};

/// Nextcloud's feed (§17; agreed format, signed separately):
///   {"version": "0.2.0", "page": "https://…", "packages": {"msi-x64": {"url": …, "sha256": …, "size": …}, …}}
/// `packageArch` is e.g. "msi-x64", "appimage-x86_64". Nullopt when the document is not a feed.
/// win-verify: `localTesting` (a development or test build whose feed comes from NCP_UPDATE_URL on http://localhost)
/// also takes downloads from http://localhost or 127.0.0.1, so the whole update can be tried against a local server.
std::optional<UpdateOffer> parseFeed(const QJsonObject &feed, const QString &packageArch, bool localTesting = false);
/// Plain HTTP to this computer (`http://localhost…`, `http://127.0.0.1…`), only ever accepted for testing.
bool isLocalHttp(const QString &url);

/// GitHub's `GET /repos/{owner}/{repo}/releases/latest`: the tag as version, the asset whose name ends with
/// `assetSuffix` (e.g. "-x64.msi", "-x86_64.AppImage") and its `digest` ("sha256:…"). Drafts and pre-releases are
/// not offered. Nullopt when the document is not a release. GitHub's answer is not signed: the updater only takes the
/// version and page from it, the download comes from the release's signed manifest (`manifestName`).
std::optional<UpdateOffer> parseGitHubRelease(const QJsonObject &release, const QString &assetSuffix);

/// The signed manifest every release carries as assets (the feed format above) and its detached Ed25519 signature
/// (base64), made by the release workflow with the release key.
inline constexpr auto manifestName = "update.json";
inline constexpr auto manifestSignatureName = "update.json.sig";
/// The HTTPS download address of the release asset named exactly `name`; empty when the release has none.
QString githubAssetUrl(const QJsonObject &release, const QString &name);

/// What the updater may do with what a feed offers (SPEC §8.10; fails closed):
/// - with a public key built in, only a feed (or GitHub manifest) with a valid signature is used at all, anything else
///   is an error;
/// - without one, the app only says that a newer version exists and opens the release page; it never downloads;
/// - the one exception is a development or test build's local feed (`NCP_UPDATE_URL`, see `chooseFeedUrl`) without a
///   key, so the installer path can be tried end to end.
enum class FeedTrust { Install, NotifyOnly, Reject };
FeedTrust feedTrust(bool haveKey, bool signatureValid, bool testingOverride);

/// Where the feed comes from: the administrator's policy (`update_url`) first, then — only in development and test
/// builds (`testingBuild`) — the `NCP_UPDATE_URL` environment variable, then the URL built in at configure time. Empty
/// means GitHub. `fromEnvironment` tells whether the environment's URL was taken.
QString chooseFeedUrl(const QString &policyUrl, const QString &environmentUrl, const QString &builtInUrl, bool testingBuild,
                      bool *fromEnvironment = nullptr);

/// Whether a daily check is due: never checked, a day or more ago, or the clock went backwards by more than a day.
bool isCheckDue(const QDateTime &lastCheck, const QDateTime &now);

} // namespace ncp::core::updates
