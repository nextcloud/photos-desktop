// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: Tests/PhotosDomainTests/DeepLinkTests.swift.

#include "domain/DeepLink.h"
#include "domain/Sharing.h"

#include <QTest>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace QTest {
template<>
char *toString(const DeepLink &link)
{
    return qstrdup(QStringLiteral("%1 [%2]").arg(link.request()).arg(int(link.kind)).toUtf8().constData());
}
template<>
char *toString(const std::optional<DeepLink> &link)
{
    return link ? toString(*link) : qstrdup("nothing");
}
} // namespace QTest

static std::optional<DeepLink> link(const char *text)
{
    return DeepLink::fromUrl(QString::fromUtf8(text));
}

static Account account(const char *server, const char *user)
{
    Account a;
    a.serverUrl = QString::fromUtf8(server);
    a.userId = QString::fromUtf8(user);
    a.loginName = a.userId;
    return a;
}

class TestDeepLink : public QObject
{
    Q_OBJECT

    const Account alice = account("https://cloud.example.com", "alice");
    const Account bob = account("https://cloud.example.com", "bob");
    const Account subpath = account("https://example.org/nextcloud", "a@b.c");
    const Account local = account("http://localhost:8089", "admin");
    QList<Account> accounts() const { return {alice, bob, subpath, local}; }

    std::optional<IncomingLink> resolve(const char *text, const Account *active) const
    {
        return IncomingLink::resolve(QString::fromUtf8(text), accounts(), active ? active->id() : QString());
    }
    static IncomingLink open(const DeepLink &l) { return {IncomingLink::Kind::Open, l, {}, {}, {}, {}}; }
    static IncomingLink switchTo(const QStringList &ids, const DeepLink &l)
    {
        return {IncomingLink::Kind::SwitchAccount, l, ids, {}, {}, {}};
    }
    static IncomingLink unknown(const QString &name) { return {IncomingLink::Kind::UnknownAccount, {}, {}, name, {}, {}}; }

private Q_SLOTS:
    void aHostAloneIsADestination()
    {
        QCOMPARE(link("nextcloudphotos://albums"), DeepLink::destination(u"albums"_s));
        QCOMPARE(link("nextcloudphotos://onThisDay"), DeepLink::destination(u"onThisDay"_s));
        QCOMPARE(link("NextcloudPhotos://memories"), DeepLink::destination(u"memories"_s));
    }

    void webRouteNamesAreMappedToDestinations()
    {
        QCOMPARE(link("nextcloudphotos://timeline"), DeepLink::destination(u"library"_s));
        QCOMPARE(link("nextcloudphotos://thisday"), DeepLink::destination(u"onThisDay"_s));
        QCOMPARE(link("nextcloudphotos://sharedalbums"), DeepLink::destination(u"sharedAlbums"_s));
    }

    void albumLinksCarryTheAlbumId()
    {
        QCOMPARE(link("nextcloudphotos://album/Lisbon%202025"), DeepLink::album(u"own:Lisbon 2025"_s));
        QCOMPARE(link("nextcloudphotos://album/own:Lisbon%202025"), DeepLink::album(u"own:Lisbon 2025"_s));
        QCOMPARE(link("nextcloudphotos://album/shared:Trip%20(alice)"), DeepLink::album(u"shared:Trip (alice)"_s));
        QCOMPARE(link("nextcloudphotos://album/shared/Trip%20(alice)"), DeepLink::album(u"shared:Trip (alice)"_s));
    }

    void anAlbumNameMayContainASlash()
    {
        QCOMPARE(link("nextcloudphotos://album/2024%2F25"), DeepLink::album(u"own:2024/25"_s));
        QCOMPARE(link("nextcloudphotos://album/2024/25"), DeepLink::album(u"own:2024/25"_s));
    }

    void photoLinksCarryTheFileId() { QCOMPARE(link("nextcloudphotos://photo/4711"), DeepLink::photo(4711)); }

    void malformedLinksAreRejected()
    {
        QVERIFY(!link("https://photo/4711"));
        QVERIFY(!link("nextcloudphotos://"));
        QVERIFY(!link("nextcloudphotos://album"));
        QVERIFY(!link("nextcloudphotos://album/own:"));
        QVERIFY(!link("nextcloudphotos://photo"));
        QVERIFY(!link("nextcloudphotos://photo/abc"));
        QVERIFY(!link("nextcloudphotos://photo/-3"));
        QVERIFY(!link("nextcloudphotos://photo/1/2"));
        QVERIFY(!link("nextcloudphotos://onThisDay/extra"));
    }

    void theRequestFormRoundTrips()
    {
        const QList<DeepLink> links{DeepLink::destination(u"places"_s), DeepLink::album(u"own:2024/25"_s),
                                    DeepLink::album(u"shared:Trip (alice)"_s), DeepLink::photo(9),
                                    DeepLink::place(u"Lisbon"_s), DeepLink::person(u"Anna Maria"_s),
                                    DeepLink::tag(u"a/b"_s), DeepLink::folder(u"/Photos/2024"_s),
                                    DeepLink::search(u"dogs at the beach"_s)};
        for (const auto &l : links)
            QCOMPARE(DeepLink::fromRequest(l.request()), l);
        QVERIFY(!DeepLink::fromRequest(QString()));
        QCOMPARE(DeepLink::fromRequest(u"memories"_s), DeepLink::destination(u"memories"_s));
    }

    void webRoutesWithANameOpenThatCollection()
    {
        QCOMPARE(link("nextcloudphotos://albums/Lisbon%202025"), DeepLink::album(u"own:Lisbon 2025"_s));
        QCOMPARE(link("nextcloudphotos://sharedalbums/Trip%20(alice)"), DeepLink::album(u"shared:Trip (alice)"_s));
        QCOMPARE(link("nextcloudphotos://places/Lisboa"), DeepLink::place(u"Lisboa"_s));
        QCOMPARE(link("nextcloudphotos://faces/Anna"), DeepLink::person(u"Anna"_s));
        QCOMPARE(link("nextcloudphotos://tags/holiday"), DeepLink::tag(u"holiday"_s));
        QCOMPARE(link("nextcloudphotos://folders/Photos/2024"), DeepLink::folder(u"/Photos/2024"_s));
        QCOMPARE(link("nextcloudphotos://search/dogs"), DeepLink::search(u"dogs"_s));
    }

    void webRoutesWithoutANameOpenTheList()
    {
        QCOMPARE(link("nextcloudphotos://places"), DeepLink::destination(u"places"_s));
        QCOMPARE(link("nextcloudphotos://faces"), DeepLink::destination(u"people"_s));
        QCOMPARE(link("nextcloudphotos://faces/unassigned"), DeepLink::destination(u"people"_s));
        QCOMPARE(link("nextcloudphotos://tags"), DeepLink::destination(u"tags"_s));
        QCOMPARE(link("nextcloudphotos://folders"), DeepLink::destination(u"folders"_s));
        QCOMPARE(link("nextcloudphotos://shared/Some/Folder"), DeepLink::destination(u"sharedWithYou"_s));
        QCOMPARE(link("nextcloudphotos://maps"), DeepLink::destination(u"map"_s));
        QCOMPARE(link("nextcloudphotos://search"), DeepLink::destination(u"search"_s));
    }

    void aLinkWithAnAccountIsNotAPlainLink() { QVERIFY(!link("nextcloudphotos://alice@cloud.example.com/albums/Trip")); }

    void emptyNamesAreRejected()
    {
        QVERIFY(!DeepLink::fromRequest(u"place/"_s));
        QVERIFY(!DeepLink::fromRequest(u"person"_s));
        QCOMPARE(DeepLink::fromRequest(u"folder"_s), DeepLink::folder(u"/"_s));
    }

    void routeSegmentsRoundTrip()
    {
        const QList<DeepLink> links{DeepLink::destination(u"onThisDay"_s), DeepLink::album(u"own:2024/25"_s),
                                    DeepLink::album(u"shared:Trip (alice)"_s), DeepLink::photo(9),
                                    DeepLink::place(u"São Paulo"_s), DeepLink::person(u"Anna"_s), DeepLink::tag(u"x"_s),
                                    DeepLink::folder(u"/Photos/2024"_s), DeepLink::search(u"cats"_s)};
        for (const auto &l : links)
            QCOMPARE(DeepLink::fromRoute(l.routeSegments()), l);
    }

    void mayOpenOnlyWhatTheLibraryShows()
    {
        MediaItem item;
        item.fileId = 5;
        QVERIFY(DeepLink::mayOpen(item));
        item.isArchived = true;
        QVERIFY(!DeepLink::mayOpen(item));
        item.isArchived = false;
        item.isLivePhotoVideo = true;
        QVERIFY(!DeepLink::mayOpen(item));
        QVERIFY(!DeepLink::mayOpen(std::nullopt));
    }

    // MARK: IncomingLink

    void aPlainLinkOpensInTheAccountShown()
    {
        QCOMPARE(resolve("nextcloudphotos://albums/Trip", &alice), open(DeepLink::album(u"own:Trip"_s)));
    }

    void theAccountShownOpensAtOnce()
    {
        QCOMPARE(resolve("nextcloudphotos://alice@cloud.example.com/albums/Trip", &alice), open(DeepLink::album(u"own:Trip"_s)));
        QCOMPARE(resolve("nextcloudphotos://admin@localhost:8089/faces/Anna", &local), open(DeepLink::person(u"Anna"_s)));
    }

    void anotherLoggedInAccountAsksFirst()
    {
        QCOMPARE(resolve("nextcloudphotos://bob@cloud.example.com/places/Rome", &alice),
                 switchTo({bob.id()}, DeepLink::place(u"Rome"_s)));
    }

    void aServerPathIsPartOfTheAccount()
    {
        QCOMPARE(resolve("nextcloudphotos://a%40b.c@example.org/nextcloud/tags/x", &alice),
                 switchTo({subpath.id()}, DeepLink::tag(u"x"_s)));
        QCOMPARE(resolve("nextcloudphotos://a%40b.c@example.org/nextcloud", &subpath), open(DeepLink::destination(u"library"_s)));
    }

    void anUnknownAccountIsExplained()
    {
        QCOMPARE(resolve("nextcloudphotos://carol@cloud.example.com/albums/Trip", &alice), unknown(u"carol@cloud.example.com"_s));
        QCOMPARE(resolve("nextcloudphotos://alice@other.example.com/albums/Trip", &alice), unknown(u"alice@other.example.com"_s));
        // The port is part of the server.
        QCOMPARE(resolve("nextcloudphotos://admin@localhost:8090/albums", &local), unknown(u"admin@localhost:8090"_s));
    }

    void linksMadeForAnAccountReadBack()
    {
        for (const auto &a : accounts()) {
            for (const auto &l : {DeepLink::album(u"own:A/B c"_s), DeepLink::album(u"shared:Trip (bob)"_s),
                                  DeepLink::person(u"Anna"_s), DeepLink::place(u"São Paulo"_s)}) {
                const QString url = l.url(a);
                QCOMPARE(IncomingLink::resolve(url, accounts(), a.id()), open(l));
            }
        }
    }

    void webLinksOfAnAccountsServerOpenTheSameRoute()
    {
        QCOMPARE(resolve("https://cloud.example.com/index.php/apps/photos/albums/Trip%202024", &alice),
                 open(DeepLink::album(u"own:Trip 2024"_s)));
        QCOMPARE(resolve("https://cloud.example.com/apps/photos/", &alice), open(DeepLink::destination(u"library"_s)));
        QCOMPARE(resolve("https://cloud.example.com/apps/photos/thisday", &alice), open(DeepLink::destination(u"onThisDay"_s)));
        QCOMPARE(resolve("https://example.org/nextcloud/index.php/apps/photos/folders/Photos", &subpath),
                 open(DeepLink::folder(u"/Photos"_s)));
    }

    void aWebLinkOfAnotherServerAsksOrExplains()
    {
        QCOMPARE(resolve("https://cloud.example.com/apps/photos/favorites", &local),
                 switchTo({alice.id(), bob.id()}, DeepLink::destination(u"favorites"_s)));
        QCOMPARE(resolve("https://photos.example.net/apps/photos/favorites", &local), unknown(u"photos.example.net"_s));
        QCOMPARE(resolve("https://example.org/apps/photos/favorites", &local), unknown(u"example.org"_s));
    }

    void publicAlbumLinksNeedNoAccount()
    {
        auto a = resolve("https://share.example.net/index.php/apps/photos/public/AbC123", nullptr);
        QVERIFY(a);
        QCOMPARE(a->kind, IncomingLink::Kind::PublicAlbum);
        QCOMPARE(a->serverUrl, QUrl(u"https://share.example.net"_s));
        QCOMPARE(a->token, u"AbC123"_s);
        auto b = resolve("https://example.org/nextcloud/apps/photos/public/tok?x=1", nullptr);
        QVERIFY(b);
        QCOMPARE(b->serverUrl, QUrl(u"https://example.org/nextcloud"_s));
        QCOMPARE(b->token, u"tok"_s);
        const auto parsed = PublicLink::parse(u"  http://localhost:8089/index.php/apps/photos/public/Xy9 "_s);
        QVERIFY(parsed);
        QCOMPARE(parsed->first, QUrl(u"http://localhost:8089"_s));
        QCOMPARE(parsed->second, u"Xy9"_s);
        QVERIFY(!PublicLink::parse(u"https://cloud.example.com/apps/photos/albums/x"_s));
        QVERIFY(!PublicLink::parse(u"https://cloud.example.com/apps/photos/public/"_s));
        QCOMPARE(PublicLink::url(u"https://cloud.example.com/"_s, u"Tok"_s),
                 u"https://cloud.example.com/index.php/apps/photos/public/Tok"_s);
    }

    void otherLinksAreNotOurs()
    {
        QVERIFY(!resolve("https://cloud.example.com/apps/files/", &alice));
        QVERIFY(!resolve("mailto:alice@example.com", &alice));
        QCOMPARE(resolve("https://cloud.example.com/apps/photos/albums/Trip/extra/photo/1", &alice),
                 open(DeepLink::album(u"own:Trip/extra/photo/1"_s)));
    }

    void onlyWebLinksOfTheServerOpen()
    {
        const QString server = u"https://cloud.example.com/nextcloud"_s;
        QVERIFY(isServerWebLink(QUrl(u"https://cloud.example.com/s/T0k3n"_s), server));
        QVERIFY(isServerWebLink(QUrl(u"http://Cloud.Example.com/s/T0k3n"_s), server));
        QVERIFY(!isServerWebLink(QUrl(u"https://evil.example.org/s/T0k3n"_s), server));
        QVERIFY(!isServerWebLink(QUrl(u"https://cloud.example.com.evil.org/s/T0k3n"_s), server));
        QVERIFY(!isServerWebLink(QUrl(u"file:///etc/passwd"_s), server));
        QVERIFY(!isServerWebLink(QUrl(u"smb://cloud.example.com/share"_s), server));
        QVERIFY(!isServerWebLink(QUrl(), server));
    }

    // MARK: Sharing rules (Apple SharingAPI.mergeCollaborators)

    void mergeKeepsWhatOthersAddedAndAppliesTheChange()
    {
        using K = Collaborator::Kind;
        const Collaborator anna{u"anna"_s, u"Anna"_s, K::User};
        const Collaborator ben{u"ben"_s, u"Ben"_s, K::User};
        const Collaborator family{u"family"_s, u"Family"_s, K::Group};
        const Collaborator carl{u"carl"_s, u"Carl"_s, K::User};
        const Collaborator link{QString(), u"Public link"_s, K::PublicLink};
        const Collaborator serverLink{u"T0k3n"_s, u"Public link"_s, K::PublicLink};
        // The user removed Ben and added the family and a link; meanwhile Carl was added elsewhere.
        const auto merged = Sharing::merge({anna, ben}, {anna, family, link}, {anna, ben, carl});
        QCOMPARE(merged, (QList<Collaborator>{anna, carl, family, link}));
        // Removing the link removes the server's link, whatever its token.
        QCOMPARE(Sharing::merge({anna, serverLink}, {anna}, {anna, serverLink}), QList<Collaborator>{anna});
        // Adding a link when the server has one already keeps the server's.
        QCOMPARE(Sharing::merge({anna}, {anna, link}, {anna, serverLink}), (QList<Collaborator>{anna, serverLink}));
        QCOMPARE(Sharing::publicLink({anna, serverLink})->id, u"T0k3n"_s);
        QVERIFY(!Sharing::publicLink({anna}));
    }
};

QTEST_GUILESS_MAIN(TestDeepLink)
#include "test_deeplink.moc"
