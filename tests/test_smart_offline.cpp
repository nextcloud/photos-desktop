// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: smart offline (Apple §15.8.1). Ported from photos-apple: Tests/PhotosDomainTests/SmartOfflinePolicyTests.swift.

#include "domain/SmartOffline.h"
#include "store/AccountStore.h"
#include "store/CacheImportanceStore.h"
#include "store/SmartOfflineStore.h"

#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;
namespace SO = domain::SmartOffline;

static qint64 day(int y, int m, int d)
{
    return QDateTime(QDate(y, m, d), QTime(12, 0), QTimeZone::UTC).toSecsSinceEpoch();
}

static const qint64 now = day(2026, 11, 24);

static SO::Candidate candidate(qint64 id, qint64 date, bool favorite = false, qint64 size = 0, bool video = false,
                               std::optional<qint64> album = std::nullopt)
{
    SO::Candidate c;
    c.fileId = id;
    c.etag = u"e"_s + QString::number(id);
    c.isVideo = video;
    c.size = size;
    c.importance.timestamp = date;
    c.importance.isFavorite = favorite;
    c.importance.albumViewedAt = album;
    return c;
}

static SO::Kept kept(qint64 id, qint64 used, qint64 bytes = 100, const QString &etag = {}, SO::Quality quality = SO::Quality::Screen)
{
    return {id, etag.isEmpty() ? u"e"_s + QString::number(id) : etag, bytes, used, quality};
}

static std::vector<SO::Ranked> rank(const std::vector<SO::Candidate> &candidates)
{
    return SO::rank(candidates, CacheImportance::Scorer(QDateTime::fromSecsSinceEpoch(now, QTimeZone::UTC), QTimeZone::UTC));
}

static QList<qint64> ids(const std::vector<SO::Ranked> &ranked)
{
    QList<qint64> result;
    for (const auto &r : ranked)
        result.append(r.candidate.fileId);
    return result;
}

static QList<qint64> sorted(QList<qint64> list)
{
    std::sort(list.begin(), list.end());
    return list;
}

class TestSmartOffline : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void budgetsGrow()
    {
        QVERIFY(SO::bytes(SO::Budget::Off) == 0);
        QVERIFY(SO::bytes(SO::Budget::Small) < SO::bytes(SO::Budget::Medium));
        QVERIFY(SO::bytes(SO::Budget::Medium) < SO::bytes(SO::Budget::Large));
        QVERIFY(SO::defaultBudget == SO::Budget::Small);
        QVERIFY(SO::budgetFromString(u"large"_s) == SO::Budget::Large);
        QVERIFY(SO::budgetFromString(u"nonsense"_s) == SO::Budget::Small);
        QVERIFY(SO::reasonFromString(SO::toString(SO::Reason::OnThisDay)) == SO::Reason::OnThisDay);
    }

    void scoresFollowTheReasons()
    {
        const auto today = rank({candidate(1, now)});
        QCOMPARE(today.size(), size_t(1));
        QVERIFY(today[0].reason == SO::Reason::Recent);
        QVERIFY(std::abs(today[0].score - 0.9) < 0.001);
        QVERIFY(rank({candidate(3, day(2024, 1, 1))}).empty()); // older than the recent months, no other reason
        const auto favorite = rank({candidate(4, day(2018, 3, 1), true)});
        QVERIFY(favorite[0].reason == SO::Reason::Favorite);
        QVERIFY(favorite[0].score >= 0.35 && favorite[0].score < 0.4);
        const auto memory = rank({candidate(5, day(2019, 11, 26))});
        QVERIFY(memory[0].reason == SO::Reason::OnThisDay);
        QVERIFY(memory[0].score > today[0].score);
        const auto album = rank({candidate(6, day(2015, 6, 1), false, 0, false, now - 3600)});
        QVERIFY(album[0].reason == SO::Reason::Album);
        QVERIFY(rank({candidate(7, day(2015, 6, 1), false, 0, false, now - 31 * 86'400)}).empty());
        // The best reason wins: a favourite from last week is "recent".
        QVERIFY(rank({candidate(8, now - 7 * 86'400, true)})[0].reason == SO::Reason::Recent);
    }

    void rankingPutsUpcomingMemoriesThenRecentPhotosFirst()
    {
        const auto ranked = rank({candidate(1, day(2010, 5, 5), true), candidate(2, now - 200 * 86'400), candidate(3, now - 86'400),
                                  candidate(4, day(2021, 11, 27)), candidate(5, day(2012, 1, 1))});
        QCOMPARE(ids(ranked), (QList<qint64>{4, 3, 1, 2}));
    }

    void planFillsTheBudgetBestFirst()
    {
        std::vector<SO::Candidate> candidates;
        for (int i = 1; i <= 10; ++i)
            candidates.push_back(candidate(i, now - i * 86'400));
        const auto plan = SO::plan(rank(candidates), {}, {}, 450, SO::Quality::Screen, 100);
        QCOMPARE(ids(plan.downloads), (QList<qint64>{1, 2, 3, 4}));
        QCOMPARE(plan.wanted, (QSet<qint64>{1, 2, 3, 4}));
        QCOMPARE(plan.wantedBytes, 400);
        QVERIFY(plan.evictions.empty());
    }

    void keptFilesAreNotDownloadedAgainAndCountWithTheirRealSize()
    {
        std::vector<SO::Candidate> candidates;
        for (int i = 1; i <= 5; ++i)
            candidates.push_back(candidate(i, now - i * 86'400));
        const auto plan = SO::plan(rank(candidates), {kept(1, now, 300)}, {}, 500, SO::Quality::Screen, 100);
        QCOMPARE(ids(plan.downloads), (QList<qint64>{2, 3}));
        QCOMPARE(plan.wantedBytes, 500);
    }

    void unwantedFilesStayUntilTheirRoomIsNeeded()
    {
        std::vector<SO::Candidate> candidates;
        for (int i = 1; i <= 3; ++i)
            candidates.push_back(candidate(i, now - i * 86'400));
        candidates.push_back(candidate(20, day(2015, 1, 1), false, 0, false, now - 40 * 86'400));
        candidates.push_back(candidate(21, day(2015, 1, 1), true));
        const auto ranked = rank(candidates);
        const std::vector<SO::Kept> old{kept(20, now - 10 * 86'400), kept(21, now - 86'400)};
        const QHash<qint64, QString> present{{20, u"e20"_s}, {21, u"e21"_s}};
        const auto roomy = SO::plan(ranked, old, present, 1000, SO::Quality::Screen, 100);
        QVERIFY(roomy.evictions.empty());
        QCOMPARE(roomy.wanted, (QSet<qint64>{1, 2, 3, 21}));
        const auto tight = SO::plan(ranked, old, present, 400, SO::Quality::Screen, 100);
        QCOMPARE(tight.evictions, std::vector<qint64>{20});
        QCOMPARE(tight.wanted, (QSet<qint64>{1, 2, 3, 21}));
        // Without the photo in the library (deleted, archived) it goes even with room to spare.
        const auto gone = SO::plan(ranked, old, {{21, u"e21"_s}}, 1000, SO::Quality::Screen);
        QCOMPARE(gone.evictions, std::vector<qint64>{20});
    }

    void evictionIsLeastRecentlyUsedFirstAndOnlyAsFarAsNeeded()
    {
        const auto ranked = rank({candidate(1, day(2016, 1, 1), true), candidate(2, day(2016, 1, 2), true), candidate(3, day(2016, 1, 3), true)});
        const auto plan = SO::plan(ranked, {kept(1, now - 5 * 86'400), kept(2, now - 86'400), kept(3, now - 9 * 86'400)}, {}, 200,
                                   SO::Quality::Screen, 100);
        QCOMPARE(plan.wanted, (QSet<qint64>{3, 2}));
        QCOMPARE(plan.evictions, std::vector<qint64>{1});
        QVERIFY(plan.downloads.empty());
    }

    void offRemovesEverything()
    {
        const auto plan = SO::plan(rank({candidate(1, now)}), {kept(1, now), kept(2, now - 86'400)}, {}, 0, SO::Quality::Screen);
        QVERIFY(plan.wanted.isEmpty());
        QVERIFY(plan.downloads.empty());
        QCOMPARE(sorted(QList<qint64>(plan.evictions.begin(), plan.evictions.end())), (QList<qint64>{1, 2}));
    }

    void changedArchivedOrOtherQualityFilesAreReplaced()
    {
        const auto plan = SO::plan(rank({candidate(1, now), candidate(2, now)}),
                                   {kept(1, now, 100, u"old"_s), kept(2, now, 100, {}, SO::Quality::Original), kept(3, now)}, {},
                                   10'000, SO::Quality::Screen, 100);
        QCOMPARE(sorted(QList<qint64>(plan.evictions.begin(), plan.evictions.end())), (QList<qint64>{1, 2, 3}));
        QCOMPARE(sorted(ids(plan.downloads)), (QList<qint64>{1, 2}));
    }

    void originalsUseTheirSizeAndVideosStayPreviews()
    {
        const auto ranked = rank({candidate(1, now, false, 4'000'000), candidate(2, now - 60, false, 900'000'000, true),
                                  candidate(3, now - 120, false, 0)});
        const auto plan = SO::plan(ranked, {}, {}, 10'000'000'000, SO::Quality::Original, 500);
        QCOMPARE(ids(plan.downloads), (QList<qint64>{1, 2, 3}));
        QCOMPARE(plan.wantedBytes, 4'000'000 + 500 + SO::defaultOriginalBytes);
        // A smaller original further down still fits where a larger one did not.
        const auto tight = SO::plan(ranked, {}, {}, 3'500'000, SO::Quality::Original, 500);
        QCOMPARE(ids(tight.downloads), (QList<qint64>{2, 3}));
        // A kept video preview stays when originals are chosen.
        const auto keptVideo = SO::plan(ranked, {kept(2, now, 500)}, {}, 10'000'000'000, SO::Quality::Original);
        QVERIFY(keptVideo.evictions.empty());
        QVERIFY(!ids(keptVideo.downloads).contains(2));
    }

    void downloadsOnlyOnUnmeteredNetworksOutsidePowerSaving()
    {
        QVERIFY(SO::mayDownload(true, false, false));
        QVERIFY(!SO::mayDownload(true, true, false));  // metered (cellular, a hotspot, marked metered)
        QVERIFY(!SO::mayDownload(true, false, true));  // power saving
        QVERIFY(!SO::mayDownload(false, false, false)); // offline
    }

    void theStoreFindsTheCandidates()
    {
        QTemporaryDir dir;
        store::AccountStore store(dir.filePath(u"library.sqlite"_s));
        store.migrate();
        const qint64 t = QDateTime::currentSecsSinceEpoch();
        auto item = [](FileId id, qint64 time, const QString &path) {
            MediaItem m;
            m.fileId = id;
            m.path = path;
            m.name = path.section(u'/', -1);
            m.mimeType = u"image/jpeg"_s;
            m.kind = MediaKind::Image;
            m.etag = u"e"_s + QString::number(id);
            m.capturedAt = double(time);
            m.modifiedAt = double(time);
            m.size = 1000 * id;
            return m;
        };
        auto recent = item(1, t - 86'400, u"/Photos/recent.jpg"_s);
        auto old = item(2, t - 5 * 365 * 86'400 - 40 * 86'400, u"/Photos/old.jpg"_s);
        auto favorite = item(3, t - 5 * 365 * 86'400 - 40 * 86'400, u"/Photos/fav.jpg"_s);
        favorite.isFavorite = true;
        auto archived = item(4, t - 86'400, u"/.archive/Photos/a.jpg"_s);
        archived.isArchived = true;
        auto motion = item(5, t - 86'400, u"/Photos/live.mov"_s);
        motion.isLivePhotoVideo = true;
        auto viewed = item(6, t - 5 * 365 * 86'400 - 40 * 86'400, u"/Photos/viewed.jpg"_s);
        store.upsert({recent, old, favorite, archived, motion, viewed});
        store::CacheImportanceStore(store.db()).noteViewed(6);
        store::SmartOfflineStore smart(store.db());
        QList<qint64> found;
        for (const auto &c : smart.candidates())
            found.append(c.fileId);
        QCOMPARE(sorted(found), (QList<qint64>{1, 3, 6})); // not the old one, the archived one, the Live Photo video

        // Kept files: stored, summarised, and the present ETags of the library's photos.
        smart.insert({1, u"e1"_s, SO::Quality::Screen, u"1-e1.webp"_s, 400, double(t), SO::Reason::Recent});
        smart.insert({3, u"e3"_s, SO::Quality::Screen, u"3-e3.webp"_s, 300, double(t), SO::Reason::Favorite});
        const auto summary = smart.summary();
        QCOMPARE(summary.count, 2);
        QCOMPARE(summary.bytes, 700);
        QCOMPARE(summary.favorites, 1);
        QVERIFY(summary.recentSince.has_value());
        QCOMPARE(smart.present({1, 3, 4, 99}), (QHash<FileId, QString>{{1, u"e1"_s}, {3, u"e3"_s}}));
        smart.remove({1});
        QCOMPARE(smart.kept().size(), size_t(1));
        smart.removeAll();
        QVERIFY(smart.kept().empty());
    }
};

QTEST_MAIN(TestSmartOffline)
#include "test_smart_offline.moc"
