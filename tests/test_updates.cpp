// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The updater's logic (SPEC §2): SemVer comparison, package detection, the feed and GitHub release formats, the
// daily schedule and the feed signature (RFC 8032 vectors and a feed signed with OpenSSL); what is trusted (fails
// closed without a key), where the feed comes from (policy over the test-only NCP_UPDATE_URL) and the installer's
// check right before it starts.

#include "core/Policy.h"
#include "core/UpdateLogic.h"
#include "core/Updates.h"
#include "core/UpdateSignature.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryFile>
#include <QTest>

using namespace ncp::core::updates;
using namespace Qt::StringLiterals;

namespace {

QByteArray readFixture(const QString &name)
{
    QFile file(QFINDTESTDATA(u"fixtures/"_s + name));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

} // namespace

class TestUpdates : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void compareVersions_data()
    {
        QTest::addColumn<QString>("a");
        QTest::addColumn<QString>("b");
        QTest::addColumn<int>("expected");
        QTest::newRow("equal") << u"0.1.0"_s << u"0.1.0"_s << 0;
        QTest::newRow("v prefix") << u"v1.2.3"_s << u"1.2.3"_s << 0;
        QTest::newRow("missing patch") << u"1.2"_s << u"1.2.0"_s << 0;
        QTest::newRow("patch") << u"0.1.0"_s << u"0.1.1"_s << -1;
        QTest::newRow("minor beats patch") << u"0.2.0"_s << u"0.1.9"_s << 1;
        QTest::newRow("numeric, not text") << u"0.10.0"_s << u"0.9.0"_s << 1;
        QTest::newRow("major") << u"2.0.0"_s << u"10.0.0"_s << -1;
        QTest::newRow("release beats pre-release") << u"1.0.0"_s << u"1.0.0-rc.1"_s << 1;
        QTest::newRow("pre-release numbers") << u"1.0.0-beta.2"_s << u"1.0.0-beta.11"_s << -1;
        QTest::newRow("alpha before beta") << u"1.0.0-alpha"_s << u"1.0.0-beta"_s << -1;
        QTest::newRow("numeric before text") << u"1.0.0-1"_s << u"1.0.0-alpha"_s << -1;
        QTest::newRow("longer pre-release") << u"1.0.0-alpha"_s << u"1.0.0-alpha.1"_s << -1;
        QTest::newRow("build metadata ignored") << u"1.0.0+20261201"_s << u"1.0.0"_s << 0;
        QTest::newRow("garbage is older") << u"latest"_s << u"0.0.1"_s << -1;
        QTest::newRow("garbage equal") << u"x"_s << u"y"_s << 0;
        QTest::newRow("negative") << u"-1.0.0"_s << u"0.0.0"_s << -1;
        QTest::newRow("four parts invalid") << u"1.2.3.4"_s << u"1.0.0"_s << -1;
        QTest::newRow("empty pre-release part") << u"1.0.0-"_s << u"0.1.0"_s << -1;
    }
    void compareVersions()
    {
        QFETCH(QString, a);
        QFETCH(QString, b);
        QFETCH(int, expected);
        QCOMPARE(ncp::core::updates::compareVersions(a, b), expected);
        QCOMPARE(ncp::core::updates::compareVersions(b, a), -expected);
    }

    void packageDetection()
    {
        using Os = PackageEnvironment::Os;
        PackageEnvironment windows;
        windows.os = Os::Windows;
        windows.appDir = u"C:/Program Files/Nextcloud Photos"_s;
        QCOMPARE(detectPackageKind(windows), PackageKind::Portable);

        // The MSI's folder, written with a trailing backslash and other case.
        windows.msiInstallDir = u"c:\\program files\\Nextcloud Photos\\"_s;
        QCOMPARE(detectPackageKind(windows), PackageKind::Msi);
        // Another copy (the CI zip) on a computer with the MSI installed does not update the installed one.
        windows.appDir = u"C:/Users/me/Downloads/nextcloud-photos-windows-x64"_s;
        QCOMPARE(detectPackageKind(windows), PackageKind::Portable);
        // Package identity wins: the MSIX is updated by the Store.
        windows.appDir = u"C:/Program Files/Nextcloud Photos"_s;
        windows.hasPackageIdentity = true;
        QCOMPARE(detectPackageKind(windows), PackageKind::Msix);

        PackageEnvironment linux;
        QCOMPARE(detectPackageKind(linux), PackageKind::System);
        linux.appImage = u"/home/me/Applications/Nextcloud_Photos-0.1.0-x86_64.AppImage"_s;
        QCOMPARE(detectPackageKind(linux), PackageKind::AppImage);
        linux.flatpakInfo = true; // $APPIMAGE leaking into a Flatpak from the host
        QCOMPARE(detectPackageKind(linux), PackageKind::Flatpak);

        PackageEnvironment mac;
        mac.os = Os::Mac;
        mac.appImage = u"/tmp/x"_s;
        QCOMPARE(detectPackageKind(mac), PackageKind::Development);

        QVERIFY(updatesItself(PackageKind::Msi));
        QVERIFY(updatesItself(PackageKind::AppImage));
        for (const auto kind : {PackageKind::Msix, PackageKind::Flatpak, PackageKind::Portable, PackageKind::System,
                                PackageKind::Development})
            QVERIFY(!updatesItself(kind));
        QCOMPARE(packageKey(PackageKind::AppImage), u"appimage"_s);
        QCOMPARE(packageKey(PackageKind::Msix), u"msix"_s);
    }

    void feed()
    {
        const QJsonObject feed = QJsonDocument::fromJson(readFixture(u"update-feed.json"_s)).object();
        QVERIFY(!feed.isEmpty());
        const auto msi = parseFeed(feed, u"msi-x64"_s);
        QVERIFY(msi);
        QCOMPARE(msi->version, u"0.2.0"_s);
        QCOMPARE(msi->page, u"https://github.com/nextcloud/photos-desktop/releases/tag/v0.2.0"_s);
        QVERIFY(msi->url.endsWith(u"NextcloudPhotos-0.2.0-x64.msi"_s));
        QCOMPARE(msi->sha256, u"3f2a9c0e8b7d6a5f4e3d2c1b0a99887766554433221100ffeeddccbbaa998877"_s); // lower-cased
        QCOMPARE(msi->size, qint64(73400320));

        // Plain HTTP and a broken checksum: the version is known, no download is offered.
        const auto arm = parseFeed(feed, u"msi-arm64"_s);
        QVERIFY(arm);
        QVERIFY(arm->url.isEmpty());
        const auto appImage = parseFeed(feed, u"appimage-x86_64"_s);
        QVERIFY(appImage);
        QVERIFY(appImage->url.isEmpty());
        const auto missing = parseFeed(feed, u"appimage-aarch64"_s);
        QVERIFY(missing);
        QCOMPARE(missing->version, u"0.2.0"_s);
        QVERIFY(missing->url.isEmpty());

        // win-verify: plain HTTP to this computer only for a local test feed.
        const QJsonObject local{{u"version"_s, u"9.0.0"_s},
                                {u"packages"_s, QJsonObject{{u"msi-x64"_s, QJsonObject{{u"url"_s, u"http://localhost:8765/new.msi"_s},
                                                                                       {u"sha256"_s, QString(64, u'a')}}}}}};
        QVERIFY(parseFeed(local, u"msi-x64"_s)->url.isEmpty());
        QCOMPARE(parseFeed(local, u"msi-x64"_s, true)->url, u"http://localhost:8765/new.msi"_s);
        QVERIFY(isLocalHttp(u"http://127.0.0.1:8765/feed.json"_s));
        QVERIFY(!isLocalHttp(u"http://localhost.example.com/feed.json"_s));
        QVERIFY(!isLocalHttp(u"https://localhost/feed.json"_s));

        QVERIFY(!parseFeed(QJsonObject(), u"msi-x64"_s));
        QVERIFY(!parseFeed(QJsonObject{{u"version"_s, u"soon"_s}}, u"msi-x64"_s));
    }

    void githubRelease()
    {
        const QJsonObject release = QJsonDocument::fromJson(readFixture(u"update-github-release.json"_s)).object();
        const auto msi = parseGitHubRelease(release, u"-x64.msi"_s);
        QVERIFY(msi);
        QCOMPARE(msi->version, u"0.3.1"_s);
        QCOMPARE(msi->page, u"https://github.com/nextcloud/photos-desktop/releases/tag/v0.3.1"_s);
        QVERIFY(msi->url.endsWith(u"NextcloudPhotos-0.3.1-x64.msi"_s)); // not the .msix
        QCOMPARE(msi->sha256, QString(64, u'c'));
        QCOMPARE(msi->size, qint64(71234567));

        const auto appImage = parseGitHubRelease(release, u"-x86_64.AppImage"_s);
        QVERIFY(appImage);
        QCOMPARE(appImage->sha256, QString(64, u'a'));
        const auto arm = parseGitHubRelease(release, u"-arm64.msi"_s);
        QVERIFY(arm);
        QVERIFY(arm->url.isEmpty());

        QJsonObject prerelease = release;
        prerelease.insert(u"prerelease"_s, true);
        QVERIFY(!parseGitHubRelease(prerelease, u"-x64.msi"_s));
        QJsonObject draft = release;
        draft.insert(u"draft"_s, true);
        QVERIFY(!parseGitHubRelease(draft, u"-x64.msi"_s));
        // GitHub's error answer ("Not Found") is no release.
        QVERIFY(!parseGitHubRelease(QJsonObject{{u"message"_s, u"Not Found"_s}}, u"-x64.msi"_s));
    }

    void githubManifest()
    {
        const QJsonObject release = QJsonDocument::fromJson(readFixture(u"update-github-release.json"_s)).object();
        QCOMPARE(githubAssetUrl(release, QString::fromLatin1(manifestName)),
                 u"https://github.com/nextcloud/photos-desktop/releases/download/v0.3.1/update.json"_s);
        QCOMPARE(githubAssetUrl(release, QString::fromLatin1(manifestSignatureName)),
                 u"https://github.com/nextcloud/photos-desktop/releases/download/v0.3.1/update.json.sig"_s);
        // Exact names only; plain HTTP is never taken.
        QVERIFY(githubAssetUrl(release, u"update"_s).isEmpty());
        QVERIFY(githubAssetUrl(release, u"json"_s).isEmpty());
        const QJsonObject http{
            {u"assets"_s, QJsonArray{QJsonObject{{u"name"_s, u"update.json"_s},
                                                 {u"browser_download_url"_s, u"http://example.com/update.json"_s}}}}};
        QVERIFY(githubAssetUrl(http, u"update.json"_s).isEmpty());
        // The unsigned answer's page must be on GitHub.
        QJsonObject elsewhere = release;
        elsewhere.insert(u"html_url"_s, u"https://evil.example.com/photos"_s);
        QVERIFY(parseGitHubRelease(elsewhere, u"-x64.msi"_s)->page.isEmpty());
    }

    void trust()
    {
        // A key is built in: a valid signature or nothing, also for a test feed.
        QCOMPARE(feedTrust(true, true, false), FeedTrust::Install);
        QCOMPARE(feedTrust(true, false, false), FeedTrust::Reject);
        QCOMPARE(feedTrust(true, false, true), FeedTrust::Reject);
        // No key: announcements only, except a development or test build's local feed.
        QCOMPARE(feedTrust(false, false, false), FeedTrust::NotifyOnly);
        QCOMPARE(feedTrust(false, true, false), FeedTrust::NotifyOnly);
        QCOMPARE(feedTrust(false, false, true), FeedTrust::Install);
    }

    void feedUrl()
    {
        const QString policy = u"https://updates.example.com/photos.json"_s;
        const QString environment = u"http://127.0.0.1:8765/feed.json"_s;
        const QString builtIn = u"https://updates.nextcloud.com/photos.json"_s;
        bool fromEnvironment = true;
        // The administrator's URL always wins.
        QCOMPARE(chooseFeedUrl(policy, environment, builtIn, true, &fromEnvironment), policy);
        QVERIFY(!fromEnvironment);
        QCOMPARE(chooseFeedUrl(policy, environment, builtIn, false, &fromEnvironment), policy);
        // NCP_UPDATE_URL only in development and test builds.
        QCOMPARE(chooseFeedUrl({}, environment, builtIn, true, &fromEnvironment), environment);
        QVERIFY(fromEnvironment);
        QCOMPARE(chooseFeedUrl({}, environment, builtIn, false, &fromEnvironment), builtIn);
        QVERIFY(!fromEnvironment);
        QCOMPARE(chooseFeedUrl({}, environment, {}, false, &fromEnvironment), QString()); // GitHub
        QCOMPARE(chooseFeedUrl({}, {}, builtIn, true, &fromEnvironment), builtIn);
        QVERIFY(!fromEnvironment);
    }

    void installerRecheck()
    {
        QTemporaryFile file;
        QVERIFY(file.open());
        const QByteArray content = QByteArray(100000, 'm') + "installer";
        file.write(content);
        file.flush();
        const QString sha256 =
            QString::fromLatin1(QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex());
        QVERIFY(ncp::core::Updates::contentMatches(file, sha256, content.size()));
        QVERIFY(ncp::core::Updates::contentMatches(file, sha256.toUpper(), 0)); // size unknown
        QVERIFY(!ncp::core::Updates::contentMatches(file, sha256, content.size() + 1));
        QVERIFY(!ncp::core::Updates::contentMatches(file, QString(), content.size()));
        // Changed after the download was checked: refused.
        file.seek(10);
        file.write("X");
        file.flush();
        QVERIFY(!ncp::core::Updates::contentMatches(file, sha256, content.size()));
        QFile closed(file.fileName());
        QVERIFY(!ncp::core::Updates::contentMatches(closed, sha256, content.size()));
    }

    void schedule()
    {
        const QDateTime now(QDate(2026, 11, 28), QTime(12, 0), QTimeZone::UTC);
        QVERIFY(isCheckDue(QDateTime(), now));
        QVERIFY(!isCheckDue(now.addSecs(-3600), now));
        QVERIFY(!isCheckDue(now.addSecs(-(24 * 3600 - 1)), now));
        QVERIFY(isCheckDue(now.addDays(-1), now));
        QVERIFY(isCheckDue(now.addDays(-30), now));
        QVERIFY(!isCheckDue(now.addSecs(3600), now)); // small clock corrections
        QVERIFY(isCheckDue(now.addDays(3), now));     // the clock was far ahead when it last checked
    }

    void signatureRfc8032_data()
    {
        QTest::addColumn<QByteArray>("publicKey");
        QTest::addColumn<QByteArray>("message");
        QTest::addColumn<QByteArray>("signature");
        // RFC 8032 §7.1, tests 1–3.
        QTest::newRow("test 1") << QByteArray::fromHex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
                                << QByteArray()
                                << QByteArray::fromHex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                                                       "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
        QTest::newRow("test 2") << QByteArray::fromHex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c")
                                << QByteArray::fromHex("72")
                                << QByteArray::fromHex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
                                                       "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
        QTest::newRow("test 3") << QByteArray::fromHex("fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025")
                                << QByteArray::fromHex("af82")
                                << QByteArray::fromHex("6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac"
                                                       "18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a");
    }
    void signatureRfc8032()
    {
        QFETCH(QByteArray, publicKey);
        QFETCH(QByteArray, message);
        QFETCH(QByteArray, signature);
        QVERIFY(verifyEd25519(message, signature, publicKey));
        // Any flipped bit in the message, the signature or the key fails.
        QByteArray changedMessage = message + 'x';
        QVERIFY(!verifyEd25519(changedMessage, signature, publicKey));
        for (const qsizetype index : {qsizetype(0), qsizetype(31), qsizetype(32), qsizetype(63)}) {
            QByteArray changed = signature;
            changed[index] = char(changed[index] ^ 0x01);
            QVERIFY2(!verifyEd25519(message, changed, publicKey), qPrintable(u"signature byte %1"_s.arg(index)));
        }
        QByteArray changedKey = publicKey;
        changedKey[5] = char(changedKey[5] ^ 0x10);
        QVERIFY(!verifyEd25519(message, signature, changedKey));
        QVERIFY(!verifyEd25519(message, signature.left(63), publicKey));
        QVERIFY(!verifyEd25519(message, signature, publicKey.left(31)));
    }

    void signedFeed()
    {
        // tests/fixtures/update-feed.json signed with `openssl pkeyutl -sign -rawin` (OpenSSL 3.5, Ed25519).
        const QByteArray key = QByteArray::fromBase64("RHlBJ0lsgFRPFfDuP0G9ZGVEcjJop9a5nU8kM7Odso4=");
        const QByteArray feed = readFixture(u"update-feed.json"_s);
        const QByteArray signature = QByteArray::fromBase64(readFixture(u"update-feed.json.sig"_s).trimmed());
        QCOMPARE(signature.size(), 64);
        QVERIFY(verifyEd25519(feed, signature, key));
        QByteArray tampered = feed;
        tampered.replace("0.2.0", "9.9.9");
        QVERIFY(!verifyEd25519(tampered, signature, key));
    }

    void policyKeys()
    {
        const auto policy = ncp::core::Policy::fromMap({{u"update_url"_s, u" https://updates.example.com/photos.json "_s},
                                                        {u"disable_update_check"_s, u"1"_s}});
        QCOMPARE(policy.updateUrl, u"https://updates.example.com/photos.json"_s);
        QVERIFY(policy.disableUpdateCheck);
        QVERIFY(!policy.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestUpdates)
#include "test_updates.moc"
