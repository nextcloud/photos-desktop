// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "UpdateLogic.h"

#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace ncp::core::updates {

namespace {

struct Version
{
    qint64 major = 0;
    qint64 minor = 0;
    qint64 patch = 0;
    QStringList prerelease;
};

std::optional<Version> parse(QString text)
{
    text = text.trimmed();
    if (text.startsWith(u'v') || text.startsWith(u'V'))
        text.remove(0, 1);
    text = text.section(u'+', 0, 0);
    const QString core = text.section(u'-', 0, 0);
    const QString prerelease = text.contains(u'-') ? text.section(u'-', 1) : QString();
    const QStringList numbers = core.split(u'.');
    if (numbers.isEmpty() || numbers.size() > 3)
        return std::nullopt;
    Version version;
    qint64 *fields[] = {&version.major, &version.minor, &version.patch};
    for (qsizetype i = 0; i < numbers.size(); ++i) {
        bool ok = false;
        *fields[i] = numbers[i].toLongLong(&ok);
        if (!ok || numbers[i].isEmpty() || *fields[i] < 0)
            return std::nullopt;
    }
    if (text.contains(u'-')) {
        version.prerelease = prerelease.split(u'.');
        for (const auto &identifier : version.prerelease) {
            if (identifier.isEmpty())
                return std::nullopt;
        }
    }
    return version;
}

int compareIdentifiers(const QString &a, const QString &b)
{
    bool aNumeric = false;
    bool bNumeric = false;
    const qint64 aValue = a.toLongLong(&aNumeric);
    const qint64 bValue = b.toLongLong(&bNumeric);
    if (aNumeric && bNumeric)
        return aValue < bValue ? -1 : (aValue > bValue ? 1 : 0);
    // Numeric identifiers have lower precedence than alphanumeric ones.
    if (aNumeric != bNumeric)
        return aNumeric ? -1 : 1;
    const int order = QString::compare(a, b, Qt::CaseSensitive);
    return order < 0 ? -1 : (order > 0 ? 1 : 0);
}

QString comparablePath(const QString &path)
{
    // Windows paths on every platform (the logic is tested everywhere).
    QString clean = path.trimmed();
    clean.replace(u'\\', u'/');
    clean = QDir::cleanPath(clean);
    while (clean.endsWith(u'/') && clean.size() > 1)
        clean.chop(1);
    return clean.toLower();
}

} // namespace

int compareVersions(const QString &a, const QString &b)
{
    const auto left = parse(a);
    const auto right = parse(b);
    if (!left || !right)
        return left ? 1 : (right ? -1 : 0);
    const qint64 l[] = {left->major, left->minor, left->patch};
    const qint64 r[] = {right->major, right->minor, right->patch};
    for (int i = 0; i < 3; ++i) {
        if (l[i] != r[i])
            return l[i] < r[i] ? -1 : 1;
    }
    // A release is newer than any of its pre-releases.
    if (left->prerelease.isEmpty() || right->prerelease.isEmpty()) {
        if (left->prerelease.isEmpty() == right->prerelease.isEmpty())
            return 0;
        return left->prerelease.isEmpty() ? 1 : -1;
    }
    const qsizetype common = std::min(left->prerelease.size(), right->prerelease.size());
    for (qsizetype i = 0; i < common; ++i) {
        if (const int order = compareIdentifiers(left->prerelease[i], right->prerelease[i]))
            return order;
    }
    if (left->prerelease.size() == right->prerelease.size())
        return 0;
    return left->prerelease.size() < right->prerelease.size() ? -1 : 1;
}

PackageKind detectPackageKind(const PackageEnvironment &environment)
{
    switch (environment.os) {
    case PackageEnvironment::Os::Mac:
        return PackageKind::Development;
    case PackageEnvironment::Os::Windows:
        if (environment.hasPackageIdentity)
            return PackageKind::Msix;
        // A copy started from somewhere else (the CI zip next to an installed MSI) must not update the installed one.
        if (!environment.msiInstallDir.isEmpty() && !environment.appDir.isEmpty() &&
            comparablePath(environment.msiInstallDir) == comparablePath(environment.appDir))
            return PackageKind::Msi;
        return PackageKind::Portable;
    case PackageEnvironment::Os::Linux:
        // Inside Flatpak $APPIMAGE could leak in from the host environment; Flatpak wins.
        if (environment.flatpakInfo)
            return PackageKind::Flatpak;
        if (!environment.appImage.isEmpty())
            return PackageKind::AppImage;
        return PackageKind::System;
    }
    return PackageKind::Development;
}

bool updatesItself(PackageKind kind)
{
    return kind == PackageKind::Msi || kind == PackageKind::AppImage;
}

QString packageKey(PackageKind kind)
{
    switch (kind) {
    case PackageKind::Development: return u"development"_s;
    case PackageKind::Msi: return u"msi"_s;
    case PackageKind::Msix: return u"msix"_s;
    case PackageKind::Portable: return u"portable"_s;
    case PackageKind::AppImage: return u"appimage"_s;
    case PackageKind::Flatpak: return u"flatpak"_s;
    case PackageKind::System: return u"system"_s;
    }
    return u"development"_s;
}

static bool isHttps(const QString &url)
{
    return url.startsWith(u"https://"_s, Qt::CaseInsensitive);
}

static bool isSha256(const QString &hex)
{
    static const QRegularExpression pattern(u"^[0-9a-f]{64}$"_s);
    return pattern.match(hex).hasMatch();
}

bool isLocalHttp(const QString &url)
{
    const QUrl parsed(url);
    return parsed.isValid() && parsed.scheme() == u"http" && (parsed.host() == u"localhost" || parsed.host() == u"127.0.0.1");
}

std::optional<UpdateOffer> parseFeed(const QJsonObject &feed, const QString &packageArch, bool localTesting)
{
    UpdateOffer offer;
    offer.version = feed.value(u"version"_s).toString().trimmed();
    if (offer.version.isEmpty() || compareVersions(offer.version, u"0.0.0"_s) < 0)
        return std::nullopt;
    if (const QString page = feed.value(u"page"_s).toString(); isHttps(page))
        offer.page = page;
    const QJsonObject package = feed.value(u"packages"_s).toObject().value(packageArch).toObject();
    const QString url = package.value(u"url"_s).toString();
    const QString sha256 = package.value(u"sha256"_s).toString().trimmed().toLower();
    // A download is only offered with a checksum: the feed's signature covers the checksum, the checksum the file.
    if ((isHttps(url) || (localTesting && isLocalHttp(url))) && isSha256(sha256)) {
        offer.url = url;
        offer.sha256 = sha256;
        offer.size = package.value(u"size"_s).toInteger();
    }
    return offer;
}

std::optional<UpdateOffer> parseGitHubRelease(const QJsonObject &release, const QString &assetSuffix)
{
    if (!release.contains(u"tag_name"_s) || release.value(u"draft"_s).toBool() || release.value(u"prerelease"_s).toBool())
        return std::nullopt;
    UpdateOffer offer;
    offer.version = release.value(u"tag_name"_s).toString().trimmed();
    if (offer.version.startsWith(u'v') || offer.version.startsWith(u'V'))
        offer.version.remove(0, 1);
    if (offer.version.isEmpty() || compareVersions(offer.version, u"0.0.0"_s) < 0)
        return std::nullopt;
    // Unsigned: only a page on GitHub (the release's own), never somewhere else.
    if (const QString page = release.value(u"html_url"_s).toString(); page.startsWith(u"https://github.com/"_s))
        offer.page = page;
    for (const auto &value : release.value(u"assets"_s).toArray()) {
        const QJsonObject asset = value.toObject();
        if (!asset.value(u"name"_s).toString().endsWith(assetSuffix, Qt::CaseInsensitive))
            continue;
        const QString url = asset.value(u"browser_download_url"_s).toString();
        if (!isHttps(url))
            continue;
        offer.url = url;
        offer.size = asset.value(u"size"_s).toInteger();
        const QString digest = asset.value(u"digest"_s).toString().trimmed().toLower();
        if (digest.startsWith(u"sha256:"_s) && isSha256(digest.mid(7)))
            offer.sha256 = digest.mid(7);
        break;
    }
    return offer;
}

QString githubAssetUrl(const QJsonObject &release, const QString &name)
{
    for (const auto &value : release.value(u"assets"_s).toArray()) {
        const QJsonObject asset = value.toObject();
        if (asset.value(u"name"_s).toString() != name)
            continue;
        const QString url = asset.value(u"browser_download_url"_s).toString();
        return isHttps(url) ? url : QString();
    }
    return {};
}

FeedTrust feedTrust(bool haveKey, bool signatureValid, bool testingOverride)
{
    if (haveKey)
        return signatureValid ? FeedTrust::Install : FeedTrust::Reject;
    return testingOverride ? FeedTrust::Install : FeedTrust::NotifyOnly;
}

QString chooseFeedUrl(const QString &policyUrl, const QString &environmentUrl, const QString &builtInUrl, bool testingBuild,
                      bool *fromEnvironment)
{
    if (fromEnvironment)
        *fromEnvironment = false;
    if (!policyUrl.trimmed().isEmpty())
        return policyUrl.trimmed();
    if (testingBuild && !environmentUrl.trimmed().isEmpty()) {
        if (fromEnvironment)
            *fromEnvironment = true;
        return environmentUrl.trimmed();
    }
    return builtInUrl.trimmed();
}

bool isCheckDue(const QDateTime &lastCheck, const QDateTime &now)
{
    if (!lastCheck.isValid())
        return true;
    const qint64 seconds = lastCheck.secsTo(now);
    constexpr qint64 day = 24 * 60 * 60;
    return seconds >= day || seconds < -day;
}

} // namespace ncp::core::updates
