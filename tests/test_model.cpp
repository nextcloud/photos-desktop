// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "model/Model.h"
#include "net/Client.h"
#include "net/Login.h"
#include "net/PhotosApi.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

class TestModel : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void serverVersion()
    {
        QCOMPARE(ServerVersion::parse(u"33.0.1.2"_s)->major, 33);
        QCOMPARE(ServerVersion::parse(u"36.0.0 dev"_s)->toString(), u"36.0.0"_s);
        QVERIFY(!ServerVersion::parse(u"dev"_s));
        QVERIFY(!(ServerVersion{32, 0, 0}.isSupported()));
        QVERIFY((ServerVersion{33, 0, 0}.isSupported()));
    }

    void userConfig()
    {
        PhotosUserConfig config;
        config.apply(u"photosSourceFolders"_s, uR"(["/Photos","/Camera"])"_s);
        config.apply(u"photosLocation"_s, u"relative"_s); // ignored: must start with /
        config.apply(u"croppedLayout"_s, u"true"_s);
        QCOMPARE(config.photosSourceFolders, (QStringList{u"/Photos"_s, u"/Camera"_s}));
        QCOMPARE(config.photosLocation, u"/Photos"_s);
        QVERIFY(config.croppedLayout);
        QCOMPARE(PhotosUserConfig::fromJson(config.toJson()), config);
        config.apply(u"photosSourceFolders"_s, u"[]"_s); // empty lists keep the old value
        QCOMPARE(config.photosSourceFolders.size(), 2);
    }

    void featuresRoundTrip()
    {
        ServerFeatures features;
        features.serverVersion = {35, 0, 1};
        features.enabled = {ServerFeature::PhotosDAV, ServerFeature::Places, ServerFeature::AlbumCover};
        features.nomediaPaths = {u"/Private"_s};
        const auto back = ServerFeatures::fromJson(features.toJson());
        QCOMPARE(back, features);
        QVERIFY(back.hasExtendedFeatures());
        QVERIFY(!back.coreOnly().has(ServerFeature::AlbumCover));
        QVERIFY(back.coreOnly().has(ServerFeature::Places));
    }

    void albumTitle()
    {
        QCOMPARE(Album::titleWithoutOwnerSuffix(u"Holiday (bob)"_s, u"bob"_s), u"Holiday"_s);
        QCOMPARE(Album::titleWithoutOwnerSuffix(u"Holiday (Bob B.)"_s, {}), u"Holiday"_s);
        QCOMPARE(Album::titleWithoutOwnerSuffix(u"Holiday"_s, u"bob"_s), u"Holiday"_s);
    }

    void connectionUrls()
    {
        const net::ServerConnection connection(QUrl(u"https://cloud.example.com/nc/"_s), u"alice"_s, u"alice"_s, u"pw"_s);
        QCOMPARE(connection.serverUrl.toString(), u"https://cloud.example.com/nc"_s);
        QCOMPARE(connection.filesUrl(u"/Photos/a b#1.jpg"_s).toString(QUrl::FullyEncoded),
                 u"https://cloud.example.com/nc/remote.php/dav/files/alice/Photos/a%20b%231.jpg"_s);
        QCOMPARE(connection.filesHref(u"/"_s), u"/files/alice"_s);
        QCOMPARE(connection.userPath(u"/nc/remote.php/dav/files/alice/Photos/x.jpg"_s).value(), u"/Photos/x.jpg"_s);
        QVERIFY(!connection.userPath(u"/nc/remote.php/dav/files/alice2/x.jpg"_s));
        QVERIFY(!connection.userPath(u"/nc/remote.php/dav/photos/alice/albums/x"_s));
    }

    void loginHelpers()
    {
        QCOMPARE(net::Login::normalizeServerAddress(u" cloud.example.com/index.php "_s)->toString(), u"https://cloud.example.com"_s);
        QVERIFY(!net::Login::normalizeServerAddress(u""_s));
        QVERIFY(net::Login::isUnencrypted(QUrl(u"http://cloud.example.com"_s)));
        QVERIFY(!net::Login::isUnencrypted(QUrl(u"http://localhost:8080"_s)));
        bool onetime = false;
        const auto credentials = net::Login::parseLoginUrl(u"nc://onetime-login/server:https://c.example&user:a%40b&password:x"_s, &onetime);
        QVERIFY(credentials);
        QVERIFY(onetime);
        QCOMPARE(credentials->loginName, u"a@b"_s);
        QCOMPARE(net::Login::keepingEncryption(QUrl(u"http://c.example/login"_s), QUrl(u"https://c.example"_s)).toString(),
                 u"https://c.example/login"_s);
    }

    void initialState()
    {
        const auto encode = [](const QByteArray &json) { return QString::fromLatin1(json.toBase64()); };
        const QString html = u"<html><input type=\"hidden\" id=\"initial-state-photos-photosSourceFolders\" value=\""_s +
                             encode(R"(["/Photos"])") + u"\"><input type='hidden' id='initial-state-photos-croppedLayout' value='"_s +
                             encode("\"true\"") + u"'><input id=\"initial-state-core-config\" value=\"e30=\"></html>"_s;
        const auto state = net::InitialStateScraper::parse(html);
        QCOMPARE(state.size(), 2);
        QCOMPARE(state.value(u"photosSourceFolders"_s).toArray().first().toString(), u"/Photos"_s);
        QCOMPARE(state.value(u"croppedLayout"_s).toString(), u"true"_s);
    }

    void capabilities()
    {
        const auto photos = QJsonDocument::fromJson(R"({"version":"9.1","features":["config-api","album-cover","nonsense"],
            "mimetypes":{"image":["image/jpeg"],"video":[]},"places":{"enabled":false},"apps":{"recognize":true}})").object();
        ServerFeatures features;
        net::FeatureDetector::applyPhotosCapability(photos, features);
        QVERIFY(features.has(ServerFeature::ConfigAPI));
        QVERIFY(features.has(ServerFeature::AlbumCover));
        QVERIFY(!features.has(ServerFeature::Places));
        QVERIFY(features.has(ServerFeature::Recognize));
        QCOMPARE(features.imageMimeTypes, QStringList{u"image/jpeg"_s});
        QCOMPARE(features.videoMimeTypes, MimeTypes::defaultVideos()); // empty list keeps the defaults
    }
};

QTEST_GUILESS_MAIN(TestModel)
#include "test_model.moc"
