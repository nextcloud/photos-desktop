// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "domain/BatchRename.h"
#include "domain/FolderRule.h"
#include "domain/GpxTrack.h"
#include "domain/SmartRule.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QTest>
#include <QTimeZone>

#include <cmath>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

static double utc(const char *text)
{
    QDateTime date = QDateTime::fromString(QString::fromLatin1(text), Qt::ISODate);
    date.setTimeZone(QTimeZone::UTC);
    return double(date.toSecsSinceEpoch());
}

static QByteArray fixture(const QString &name)
{
    QFile file(QFINDTESTDATA(u"fixtures/"_s + name));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

class TestOrganize : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // MARK: GPX parsing

    void parsesGpx()
    {
        GpxTrack::Error error = GpxTrack::Error::Unreadable;
        const auto track = GpxTrack::parse(fixture(u"organize-track.gpx"_s), &error);
        QCOMPARE(error, GpxTrack::Error::None);
        QCOMPARE(track.name, u"Lisbon walk"_s);
        // (0,0) and the point without a time are left out; the waypoint without a zone is UTC and sorts first.
        QCOMPARE(track.points.size(), 4);
        QCOMPARE(track.points[0].time, utc("2024-06-14T09:30:00"));
        QCOMPARE(track.points[1].latitude, 38.70);
        QCOMPARE(track.points[1].altitude.value_or(-1), 10.0);
        QVERIFY(!track.points[3].altitude);
        QCOMPARE(track.points[3].time, utc("2024-06-14T10:50:00") + 0.5);
        QCOMPARE(track.start(), utc("2024-06-14T09:30:00"));
    }

    void parsesKml()
    {
        const auto track = GpxTrack::parse(fixture(u"organize-track.kml"_s));
        QCOMPARE(track.name, u"Ride"_s);
        QCOMPARE(track.points.size(), 3);
        QCOMPARE(track.points[1].longitude, -9.10);
        QCOMPARE(track.points[2].latitude, 38.80);
        QCOMPARE(track.points[2].altitude.value_or(0), 7.0);
        // 13:00+02:00 is 11:00 UTC: the placemark comes first.
        QCOMPARE(track.points[0].time, utc("2024-06-14T11:00:00"));
    }

    void rejectsOtherFiles()
    {
        GpxTrack::Error error = GpxTrack::Error::None;
        QVERIFY(GpxTrack::parse("not xml at all", &error).isEmpty());
        QCOMPARE(error, GpxTrack::Error::Unreadable);
        QVERIFY(GpxTrack::parse("<html><body/></html>", &error).isEmpty());
        QCOMPARE(error, GpxTrack::Error::Unreadable);
        QVERIFY(GpxTrack::parse("<gpx><trk><trkseg><trkpt lat=\"1\" lon=\"2\"/></trkseg></trk></gpx>", &error).isEmpty());
        QCOMPARE(error, GpxTrack::Error::NoTimedPoints);
    }

    void parsesTimes()
    {
        QCOMPARE(GpxTrack::parseTime(u"2024-06-14T10:00:00Z"_s), utc("2024-06-14T10:00:00"));
        QCOMPARE(GpxTrack::parseTime(u"2024-06-14T12:00:00+02:00"_s), utc("2024-06-14T10:00:00"));
        QCOMPARE(GpxTrack::parseTime(u"2024-06-14T10:00:00.250Z"_s), utc("2024-06-14T10:00:00") + 0.25);
        QCOMPARE(GpxTrack::parseTime(u"2024-06-14T10:00:00"_s), utc("2024-06-14T10:00:00"));
        QVERIFY(std::isnan(GpxTrack::parseTime(u"yesterday"_s)));
    }

    void mergesTracks()
    {
        const auto gpx = GpxTrack::parse(fixture(u"organize-track.gpx"_s));
        const auto kml = GpxTrack::parse(fixture(u"organize-track.kml"_s));
        const auto merged = GpxTrack::merged({kml, gpx});
        QCOMPARE(merged.points.size(), 7);
        QCOMPARE(merged.name, u"Ride"_s);
        for (qsizetype i = 1; i < merged.points.size(); ++i)
            QVERIFY(merged.points[i - 1].time <= merged.points[i].time);
    }

    // MARK: Time matching

    void interpolatesBetweenClosePoints()
    {
        const auto track = GpxTrack::parse(fixture(u"organize-track.gpx"_s));
        const auto matches = GpxTagger::match({{1, utc("2024-06-14T10:05:00")}}, track);
        QCOMPARE(matches.size(), 1);
        QVERIFY(matches[0].interpolated);
        QVERIFY(std::abs(matches[0].latitude - 38.705) < 1e-9);
        QVERIFY(std::abs(matches[0].longitude - -9.135) < 1e-9);
        QCOMPARE(matches[0].altitude.value_or(0), 20.0);
        QCOMPARE(matches[0].distance, 300.0);
    }

    void usesNearestPointAcrossGaps()
    {
        const auto track = GpxTrack::parse(fixture(u"organize-track.gpx"_s));
        // 10:10 → 10:50 is a 40-minute gap: no interpolation; 10:12 is 2 minutes from the 10:10 point.
        auto matches = GpxTagger::match({{1, utc("2024-06-14T10:12:00")}}, track);
        QCOMPARE(matches.size(), 1);
        QVERIFY(!matches[0].interpolated);
        QCOMPARE(matches[0].latitude, 38.71);
        QCOMPARE(matches[0].distance, 120.0);
        // 10:30 is 20 minutes from both: outside the default tolerance of 5 minutes, inside 25.
        QVERIFY(GpxTagger::match({{2, utc("2024-06-14T10:30:00")}}, track).isEmpty());
        QCOMPARE(GpxTagger::match({{2, utc("2024-06-14T10:30:00")}}, track, 0, 25 * 60).size(), 1);
        // Before the first and after the last point: the nearest within the tolerance.
        QCOMPARE(GpxTagger::match({{3, utc("2024-06-14T09:27:00")}}, track).size(), 1);
        QVERIFY(GpxTagger::match({{4, utc("2024-06-14T12:00:00")}}, track).isEmpty());
        // A larger interpolation gap bridges the 40 minutes.
        matches = GpxTagger::match({{5, utc("2024-06-14T10:30:00")}}, track, 0, 300, 3600);
        QCOMPARE(matches.size(), 1);
        QVERIFY(matches[0].interpolated);
    }

    void appliesCameraOffset()
    {
        const auto track = GpxTrack::parse(fixture(u"organize-track.gpx"_s));
        // The camera was two hours behind: its 08:05 is 10:05 on the track.
        QVERIFY(GpxTagger::match({{1, utc("2024-06-14T08:05:00")}}, track).isEmpty());
        const auto matches = GpxTagger::match({{1, utc("2024-06-14T08:05:00")}}, track, 7200);
        QCOMPARE(matches.size(), 1);
        QVERIFY(matches[0].interpolated);
    }

    void suggestsOffset()
    {
        const auto track = GpxTrack::parse(fixture(u"organize-track.gpx"_s));
        const QList<GpxTagger::Photo> photos{
            {1, utc("2024-06-14T08:02:00")}, {2, utc("2024-06-14T08:05:00")}, {3, utc("2024-06-14T08:08:00")}};
        QCOMPARE(GpxTagger::suggestedOffset(photos, track).value_or(-1), 7200.0);
        // Photos on the track already: no offset needed (closest to zero among the best).
        QCOMPARE(GpxTagger::suggestedOffset({{1, utc("2024-06-14T10:02:00")}}, track).value_or(-1), 0.0);
        QVERIFY(!GpxTagger::suggestedOffset({{1, utc("2020-01-01T00:00:00")}}, track));
        // Three photos with known positions decide: the offset whose positions agree with theirs.
        const QList<GpxTagger::Photo> located{{1, utc("2024-06-14T09:05:00"), 38.705, -9.135},
                                              {2, utc("2024-06-14T09:00:00"), 38.70, -9.14},
                                              {3, utc("2024-06-14T09:10:00"), 38.71, -9.13}};
        QCOMPARE(GpxTagger::suggestedOffset(located, track).value_or(-1), 3600.0);
    }

    void longitudeTakesShortWay()
    {
        QCOMPARE(GpxTagger::interpolateLongitude(179, -179, 0.5), 180.0);
        QCOMPARE(GpxTagger::interpolateLongitude(-179, 179, 0.25), -179.5);
        QCOMPARE(GpxTagger::interpolateLongitude(10, 20, 0.5), 15.0);
        QVERIFY(std::abs(GpxTagger::distanceMeters(38.70, -9.14, 38.71, -9.13) - 1420) < 20);
    }

    // MARK: Rename

    void rendersTokens()
    {
        BatchRename::File file{1, u"IMG_1234.JPG"_s, u"/Photos"_s, utc("2024-06-14T10:05:09"), 7200, u"Lisbon"_s, u"Portugal"_s};
        QCOMPARE(BatchRename::render(u"{date} {place} {counter}"_s, file, 1), u"2024-06-14 Lisbon 001"_s);
        QCOMPARE(BatchRename::render(u"{year}{month}{day}_{time}"_s, file, 1), u"20240614_12-05-09"_s);
        QCOMPARE(BatchRename::render(u"{name}-{counter:5}"_s, file, 7), u"IMG_1234-00007"_s);
        QCOMPARE(BatchRename::render(u"{country}/{foo} {"_s, file, 1), u"Portugal-{foo} {"_s);
        // Without an offset: UTC, as the server reads an EXIF time without one.
        file.offset.reset();
        QCOMPARE(BatchRename::render(u"{time}"_s, file, 1), u"10-05-09"_s);
        // Nothing left: the old name.
        QCOMPARE(BatchRename::render(u"{place}"_s, BatchRename::File{2, u"a.jpg"_s}, 1), u"a"_s);
    }

    void namesAreUniqueAndFollowTime()
    {
        const QList<BatchRename::File> files{
            {1, u"b.jpg"_s, u"/P"_s, 200}, {2, u"a.heic"_s, u"/P"_s, 100}, {3, u"c.jpg"_s, u"/Q"_s, 300}, {4, u"d.jpg"_s, u"/P"_s, 400}};
        auto names = BatchRename::names(u"Trip {counter}"_s, files, 1);
        QCOMPARE(names.value(2), u"Trip 001.heic"_s);
        QCOMPARE(names.value(1), u"Trip 002.jpg"_s);
        QCOMPARE(names.value(3), u"Trip 003.jpg"_s);
        // Taken in the folder (case-insensitive) and within the batch.
        names = BatchRename::names(u"Same"_s, files, 1, {{u"/P"_s, {u"SAME.jpg"_s, u"b.jpg"_s}}});
        QCOMPARE(names.value(1), u"Same (2).jpg"_s);
        QCOMPARE(names.value(4), u"Same (3).jpg"_s);
        QCOMPARE(names.value(2), u"Same.heic"_s);
        QCOMPARE(names.value(3), u"Same.jpg"_s);
        // A file may keep its own name.
        names = BatchRename::names(u"{name}"_s, {{1, u"b.jpg"_s, u"/P"_s, 0}}, 1, {{u"/P"_s, {u"b.jpg"_s}}});
        QCOMPARE(names.value(1), u"b.jpg"_s);
    }

    void sanitizesNames()
    {
        QCOMPARE(BatchRename::sanitized(u"  ..a/b:c  d__ "_s, u"x"_s), u"a-b-c d"_s);
        QCOMPARE(BatchRename::sanitized(u" . "_s, u"x"_s), u"x"_s);
        QCOMPARE(BatchRename::sanitized(QString(300, u'a'), u"x"_s).size(), 200);
        QCOMPARE(BatchRename::extension(u"x.tar.gz"_s), u"gz"_s);
        QCOMPARE(BatchRename::baseName(u".hidden"_s), u".hidden"_s);
    }

    // MARK: Smart rules

    void ruleJsonRoundTrip()
    {
        SmartRule rule;
        rule.match = SmartRule::Match::All;
        SmartCondition place{SmartCondition::Type::Place, u"Lisbon"_s};
        place.negated = true;
        SmartCondition group{SmartCondition::Type::Group};
        group.children = {SmartCondition{SmartCondition::Type::Tag, u"beach"_s}, SmartCondition{SmartCondition::Type::Tag, u"lake"_s}};
        SmartCondition range{SmartCondition::Type::DateRange};
        range.start = 100;
        range.end = 200;
        SmartCondition recent{SmartCondition::Type::WithinLastDays};
        recent.days = 30;
        rule.conditions = {place, group, range, recent, SmartCondition{SmartCondition::Type::Favorite}};
        rule.newestFirst = false;
        rule.limit = 50;
        const QJsonObject json = rule.toJson();
        QCOMPARE(json.value(u"rule").toObject().value(u"all").toArray().first().toObject().value(u"not").toObject().value(u"type").toString(),
                 u"place"_s);
        QCOMPARE(SmartRule::fromJson(json), rule);
        QCOMPARE(SmartRule::fromJsonString(rule.toJsonString()), rule);
        QVERIFY(SmartRule::isRuleJson(rule.toJsonString()));
        QVERIFY(!SmartRule::isRuleJson(u"[{\"kind\":\"favorites\"}]"_s));

        rule.match = SmartRule::Match::None;
        QVERIFY(rule.ruleJson().value(u"not").toObject().contains(u"any"));
        QCOMPARE(SmartRule::fromJson(rule.toJson()).match, SmartRule::Match::None);
    }

    void keepsUnknownConditions()
    {
        const QString text = u"{\"version\":1,\"rule\":{\"any\":[{\"type\":\"rating\",\"min\":4},"
                             u"{\"not\":{\"type\":\"flag\",\"value\":\"rejected\"}},{\"type\":\"favorite\"}]}}"_s; // create-finish: lens is known now
        const auto rule = SmartRule::fromJsonString(text);
        QCOMPARE(rule.match, SmartRule::Match::Any);
        QCOMPARE(rule.conditions.size(), 3);
        QCOMPARE(rule.conditions[0].type, SmartCondition::Type::Unsupported);
        QCOMPARE(rule.conditions[1].type, SmartCondition::Type::Unsupported);
        QVERIFY(rule.conditions[1].negated);
        // Written back as it came.
        const auto array = rule.ruleJson().value(u"any").toArray();
        QCOMPARE(array[0].toObject().value(u"min").toInt(), 4);
        QCOMPARE(array[1].toObject().value(u"not").toObject().value(u"type").toString(), u"flag"_s);
    }

    void incompleteConditionsAreLeftOut()
    {
        SmartRule rule;
        rule.conditions = {SmartCondition{SmartCondition::Type::Place, u"  "_s}, SmartCondition{SmartCondition::Type::DateRange}};
        QVERIFY(rule.isEmpty());
        rule.conditions.append(SmartCondition{SmartCondition::Type::Favorite});
        QCOMPARE(rule.effectiveConditions().size(), 1);
        QVERIFY(!rule.summary().isEmpty());
        QVERIFY(!rule.needsCamera());
        rule.conditions.append(SmartCondition{SmartCondition::Type::Camera, u"Canon"_s});
        QVERIFY(rule.needsCamera());
    }

    void convertsSearchChips()
    {
        auto rule = SmartRule::fromSearchFilters(
            {SearchFilter::place(u"Lisbon"_s), SearchFilter::place(u"Porto"_s), SearchFilter::favorites(), SearchFilter::videos()});
        QCOMPARE(rule.match, SmartRule::Match::All);
        QCOMPARE(rule.conditions.size(), 3);
        QCOMPARE(rule.conditions[0].type, SmartCondition::Type::Group);
        QVERIFY(!rule.conditions[0].groupAll);
        QCOMPARE(rule.conditions[0].children.size(), 2);
        QCOMPARE(rule.conditions[1].type, SmartCondition::Type::Favorite);
        QCOMPARE(rule.conditions[2].value, u"video"_s);
        // One kind only: Any.
        rule = SmartRule::fromSearchFilters({SearchFilter::person(u"Anna"_s), SearchFilter::person(u"Ben"_s)});
        QCOMPARE(rule.match, SmartRule::Match::Any);
        QCOMPARE(rule.conditions.size(), 2);
        // File types become names; RAW a media type.
        rule = SmartRule::fromSearchFilters({SearchFilter::fileType(u"jpeg"_s)});
        QCOMPARE(rule.match, SmartRule::Match::Any);
        QCOMPARE(rule.conditions[0].value, u".jpg"_s);
        rule = SmartRule::fromSearchFilters({SearchFilter::fileType(u"raw"_s)});
        QCOMPARE(rule.conditions[0].type, SmartCondition::Type::MediaType);
    }

    // MARK: Folder rules

    void foldersContainOnlyTheirOwn()
    {
        using namespace FolderRulePlanner;
        QVERIFY(isInFolder(u"/Photos/Cam/a.jpg"_s, u"/Photos/Cam"_s, false));
        QVERIFY(isInFolder(u"/Photos/Cam/a.jpg"_s, u"/Photos/Cam/"_s, false));
        QVERIFY(!isInFolder(u"/Photos/Camera/a.jpg"_s, u"/Photos/Cam"_s, true));
        QVERIFY(!isInFolder(u"/Photos/Cam/2024/a.jpg"_s, u"/Photos/Cam"_s, false));
        QVERIFY(isInFolder(u"/Photos/Cam/2024/a.jpg"_s, u"/Photos/Cam"_s, true));
        QVERIFY(isInFolder(u"/a.jpg"_s, u"/"_s, false));
        QCOMPARE(dateFolder(u"/Inbox"_s, u"{year}/{month}"_s, utc("2024-12-31T23:30:00"), 3600), u"/Inbox/2025/01"_s);
        QCOMPARE(dateFolder(u"/Inbox/"_s, u"{year}/../{year}-{month}-{day}"_s, utc("2024-06-14T10:00:00"), 0),
                 u"/Inbox/2024/2024-06-14"_s);
    }

    void plansMovesAndAlbums()
    {
        using namespace FolderRulePlanner;
        FolderRule move;
        move.id = u"m"_s;
        move.folder = u"/Inbox"_s;
        move.createdAt = 1000;
        FolderRule album;
        album.id = u"a"_s;
        album.folder = u"/Inbox"_s;
        album.includeSubfolders = true;
        album.action = FolderRule::Action::AddToAlbum;
        album.album = u"Best Of"_s;
        album.includesExisting = true;
        album.createdAt = 1000;

        QList<Photo> photos;
        auto photo = [](FileId id, const QString &path, double arrived) {
            Photo p;
            p.fileId = id;
            p.path = path;
            p.time = utc("2024-06-14T10:00:00");
            p.offset = 0;
            p.arrivedAt = arrived;
            return p;
        };
        photos << photo(1, u"/Inbox/new.jpg"_s, 2000);
        photos << photo(2, u"/Inbox/old.jpg"_s, 500);                // before the rule: only the album rule (existing)
        photos << photo(3, u"/Inbox/2024/06/sorted.jpg"_s, 2000);    // already sorted: not moved again
        photos << photo(4, u"/Elsewhere/x.jpg"_s, 2000);
        photos << photo(5, u"/Inbox/live.heic"_s, 2000);
        photos.last().livePhotoPeer = 6;
        photos << photo(6, u"/Inbox/live.mov"_s, 2000);
        photos.last().isLivePhotoVideo = true;
        photos.last().livePhotoPeer = 5;
        photos << photo(7, u"/Inbox/handled.jpg"_s, 2000);
        photos << photo(8, u"/Inbox/shared.jpg"_s, 2000);
        photos.last().isOwn = false;

        const auto steps = plan({move, album}, photos, {{u"m"_s, {7}}}, {{u"best of"_s, {3}}});
        QStringList moves, adds;
        for (const auto &step : steps) {
            if (step.ruleId == u"m")
                moves << QString::number(step.fileId) + u'>' + step.destination;
            else
                adds << QString::number(step.fileId);
        }
        QCOMPARE(moves, (QStringList{u"1>/Inbox/2024/06/new.jpg"_s, u"5>/Inbox/2024/06/live.heic"_s, u"6>/Inbox/2024/06/live.mov"_s}));
        QCOMPARE(adds, (QStringList{u"1"_s, u"2"_s, u"5"_s, u"7"_s}));

        // At most n per rule and run.
        QCOMPARE(plan({album}, photos, {}, {}, 2).size(), 2);
        // Disabled or incomplete rules do nothing.
        album.album = u" "_s;
        QVERIFY(plan({album}, photos, {}, {}).isEmpty());
    }

    void folderRuleJson()
    {
        FolderRule rule;
        rule.id = u"x"_s;
        rule.name = u"Inbox"_s;
        rule.folder = u"/Inbox"_s;
        rule.action = FolderRule::Action::AddToAlbum;
        rule.album = u"Trip"_s;
        rule.createdAt = 12;
        QCOMPARE(FolderRule::fromJson(rule.toJson()), rule);
        auto json = rule.toJson();
        json[u"action"_s] = u"teleport"_s;
        QVERIFY(!FolderRule::fromJson(json).isRunnable());
    }

    void leaseOneDeviceAtATime()
    {
        using namespace FolderRuleLease;
        const double now = 1'800'000'000;
        const QByteArray mine = make(u"me"_s, u"Desk"_s, now);
        // Foundation's reference date, as the Apple app writes it.
        QCOMPARE(QJsonDocument::fromJson(mine).object().value(u"expiresAt").toDouble(), now + 600 - 978'307'200);
        QVERIFY(canAcquire({}, u"other"_s, now));
        QVERIFY(canAcquire(mine, u"me"_s, now + 10));
        QString heldBy;
        QVERIFY(!canAcquire(mine, u"other"_s, now + 10, &heldBy));
        QCOMPARE(heldBy, u"Desk"_s);
        QVERIFY(canAcquire(mine, u"other"_s, now + 601));
    }
};

QTEST_GUILESS_MAIN(TestOrganize)
#include "test_organize.moc"
