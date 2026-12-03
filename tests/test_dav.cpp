// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "net/Dav.h"
#include "net/PhotosApi.h"

#include <QFile>
#include <QTest>

using namespace ncp;
using namespace ncp::dav;
using namespace Qt::StringLiterals;

static QByteArray fixture(const char *name)
{
    QFile file(QFINDTESTDATA(QString::fromLatin1("fixtures/") + QString::fromLatin1(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

class TestDav : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void searchBody()
    {
        Search search;
        search.select = {prop::fileId, prop::etag};
        search.scopes = {{u"/files/alice/Photos & More"_s}};
        search.condition = Condition::all({Condition::any({Condition::eq(prop::contentType, u"image/jpeg"_s)}),
                                           Condition::lt(prop::metadataOriginalDateTime, u"100"_s)});
        search.orderBy = {{prop::metadataOriginalDateTime, true}};
        search.limit = 1000;
        const QString body = QString::fromUtf8(search.body());
        QVERIFY(body.contains(u"<d:href>/files/alice/Photos &amp; More</d:href>"_s));
        QVERIFY(body.contains(u"<d:and><d:eq><d:prop><d:getcontenttype/></d:prop><d:literal>image/jpeg</d:literal></d:eq>"_s));
        QVERIFY(body.contains(u"<d:lt><d:prop><nc:metadata-photos-original_date_time/></d:prop><d:literal>100</d:literal></d:lt></d:and>"_s));
        QVERIFY(body.contains(u"<d:descending/>"_s));
        QVERIFY(body.contains(u"<d:nresults>1000</d:nresults>"_s));
        QCOMPARE(search.condition->operatorCount(), 4);
        QCOMPARE(Condition::likeEscaped(u"50%_a\\b"_s), u"50\\%\\_a\\\\b"_s);
    }

    void proppatchEscapes()
    {
        const QString body = QString::fromUtf8(proppatchBody({{prop::location, {u"<Rome & Co>"_s}}}, {prop::cover}));
        QVERIFY(body.contains(u"<nc:location>&lt;Rome &amp; Co&gt;</nc:location>"_s));
        QVERIFY(body.contains(u"<d:remove><d:prop><nc:cover/></d:prop></d:remove>"_s));
    }

    void parseMediaItem()
    {
        const auto resources = parseMultiStatus(fixture("multistatus-media.xml"));
        QVERIFY(resources);
        QCOMPARE(resources->size(), size_t(2));
        const auto &file = resources->at(0);
        QVERIFY(file.missing.contains(prop::metadataCaption));
        QVERIFY(!file.isCollection());
        QVERIFY(resources->at(1).isCollection());
        const net::ServerConnection connection(QUrl(u"https://c.example/nc"_s), u"alice"_s, u"alice"_s, u"x"_s);
        const auto item = net::MediaParser::mediaItem(file, connection);
        QVERIFY(item);
        QCOMPARE(item->fileId, 42);
        QCOMPARE(item->path, u"/Photos/2026/IMG 1.HEIC"_s);
        QCOMPARE(item->etag, u"abc"_s);
        QVERIFY(item->kind == MediaKind::Image);
        QVERIFY(item->isFavorite);
        QCOMPARE(*item->width, 4032);
        QCOMPARE(*item->latitude, 48.1);
        QCOMPARE(item->place, u"München & Umgebung"_s);
        QCOMPARE(item->livePhotoPeer.value_or(0), 43);
        QCOMPARE(item->capturedAt.value_or(0), 1760443200.0);
        QCOMPARE(item->modifiedAt, 1760443200.0);
        QVERIFY(item->isLivePhoto());
        QVERIFY(!net::MediaParser::mediaItem(resources->at(1), connection));
    }

    void httpDates()
    {
        QCOMPARE(parseHttpDate(u"Tue, 14 Oct 2025 12:00:00 GMT"_s).value_or(0), 1760443200.0);
        QCOMPARE(formatHttpDate(1760443200), u"Tue, 14 Oct 2025 12:00:00 GMT"_s);
        QCOMPARE(isoDate(1760443200.7), u"2025-10-14T12:00:00Z"_s);
        QCOMPARE(number(12.0), u"12"_s);
    }

    void notMultistatus()
    {
        QVERIFY(!parseMultiStatus("<html>nope</html>"));
        QVERIFY(!parseMultiStatus("<<<"));
    }

    void textDecodedOnce()
    {
        // The XML parser decodes entities; a name that holds "&amp;" literally keeps it.
        // (No raw string literal: moc does not read past one here.)
        const QByteArray xml = "<?xml version=\"1.0\"?>"
                               "<d:multistatus xmlns:d=\"DAV:\" xmlns:nc=\"http://nextcloud.org/ns\">"
                               "<d:response><d:href>/remote.php/dav/photos/alice/albums/x/</d:href>"
                               "<d:propstat><d:prop>"
                               "<nc:file-name>Tom &amp;amp; Jerry &amp;lt;3 &amp;quot;.jpg</nc:file-name>"
                               "<nc:location>Rock &amp; Roll &lt;Hall&gt;</nc:location>"
                               "<nc:dateRange>{&quot;start&quot;:1,&quot;end&quot;:2}</nc:dateRange>"
                               "<nc:filters>{&amp;quot;a&amp;quot;:1}</nc:filters>"
                               "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat>"
                               "</d:response></d:multistatus>";
        const auto resources = parseMultiStatus(xml);
        QVERIFY(resources && resources->size() == 1);
        const auto &resource = resources->front();
        QCOMPARE(resource.string(prop::fileName).value_or(QString()), u"Tom &amp; Jerry &lt;3 &quot;.jpg"_s);
        QCOMPARE(resource.string(prop::location).value_or(QString()), u"Rock & Roll <Hall>"_s);
        QCOMPARE(resource.jsonText(prop::dateRange).value_or(QString()), u"{\"start\":1,\"end\":2}"_s);
        // JSON escaped once more by a server: decoded once more, because only that makes it JSON.
        QCOMPARE(resource.jsonText(prop::filters).value_or(QString()), u"{\"a\":1}"_s);
        QCOMPARE(resource.string(prop::filters).value_or(QString()), u"{&quot;a&quot;:1}"_s);
    }
};

QTEST_GUILESS_MAIN(TestDav)
#include "test_dav.moc"
