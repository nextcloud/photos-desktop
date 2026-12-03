// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// d8-quality: the importance-aware cache (SPEC §5.5, Apple §18.2). Ported from photos-apple:
// Tests/PhotosDomainTests/CacheImportanceTests.swift (same inputs and expected outputs).

#include "domain/CacheImportance.h"

#include "ThreadCpuTimer.h"

#include <QElapsedTimer>
#include <QTest>

#include <set>

using namespace ncp::domain;

namespace {
const QTimeZone utc = QTimeZone::UTC;

QDateTime day(int y, int m, int d)
{
    return QDateTime(QDate(y, m, d), QTime(0, 0), utc);
}
qint64 secs(const QDateTime &date)
{
    return date.toSecsSinceEpoch();
}

constexpr qint64 reference = 978'307'200 + 800'000'000;

CacheEviction::File file(qint64 size, double age, CachePool pool = CachePool::Thumbnails, quint8 tier = 0, bool kept = false,
                         bool exempt = false)
{
    return {size, reference - qint64(age), pool, tier, kept, exempt};
}
} // namespace

class TestCache : public QObject
{
    Q_OBJECT

    const QDateTime now = day(2026, 11, 24);

    CacheImportance::Score score(const CacheImportance::Signals &input) const
    {
        return CacheImportance::score(input, now, utc);
    }
    static CacheImportance::Signals at(const QDateTime &date)
    {
        CacheImportance::Signals s;
        s.timestamp = secs(date);
        return s;
    }

private Q_SLOTS:
    void theOldReasonsScoreAsSmartOfflineDidBefore()
    {
        using R = CacheImportance::Reason;
        const auto recent = score(at(now));
        QCOMPARE(recent.reason, R::Recent);
        QVERIFY(qAbs(recent.score - 0.9) < 0.001);
        QVERIFY(qAbs(score(at(now.addDays(-60))).score - 0.45) < 0.001);
        QCOMPARE(score(at(day(2024, 1, 1))).reason, R::None);
        const auto memory = score(at(day(2019, 11, 26)));
        QCOMPARE(memory.reason, R::OnThisDay);
        QVERIFY(qAbs(memory.score - 0.98) < 0.001);
        auto favorite = at(day(2018, 3, 1));
        favorite.isFavorite = true;
        const auto fav = score(favorite);
        QCOMPARE(fav.reason, R::Favorite);
        QVERIFY(fav.score >= 0.35 && fav.score < 0.4);
        auto album = at(day(2016, 5, 5));
        album.albumViewedAt = secs(now.addDays(-7));
        QCOMPARE(score(album).reason, R::Album);
        QVERIFY(qAbs(score(album).score - 0.3) < 0.001);
        album.albumViewedAt = secs(now.addDays(-31));
        QCOMPARE(score(album).reason, R::None);
    }

    void recentlyViewedRanksByRecencyAndRepeats()
    {
        const auto viewed = [&](qint64 viewedAt, int count) {
            auto s = at(day(2015, 6, 1));
            s.viewedAt = viewedAt;
            s.viewCount = count;
            return score(s);
        };
        QCOMPARE(viewed(secs(now), 1).reason, CacheImportance::Reason::Viewed);
        QVERIFY(qAbs(viewed(secs(now), 1).score - 0.7) < 0.001);
        QVERIFY(qAbs(viewed(secs(now), 9).score - 0.8) < 0.001);
        QVERIFY(qAbs(viewed(secs(now.addDays(-14)), 1).score - 0.35) < 0.001);
        QCOMPARE(viewed(secs(now.addDays(-91)), 3).reason, CacheImportance::Reason::None);
        auto oldFavorite = at(day(2015, 6, 1));
        oldFavorite.isFavorite = true;
        const double yesterday = viewed(secs(now.addDays(-1)), 1).score;
        QVERIFY(yesterday > score(oldFavorite).score);
        QVERIFY(yesterday > score(at(now.addDays(-120))).score);
    }

    void rolesRankInTheirOrder()
    {
        using R = CacheImportance::Reason;
        const std::vector<std::pair<int, R>> order = {{CacheImportance::MemoryCover, R::MemoryCover},
                                                      {CacheImportance::KeyPhoto, R::KeyPhoto},
                                                      {CacheImportance::Cover, R::Cover},
                                                      {CacheImportance::Face, R::Face}};
        double previous = 2;
        for (const auto &[role, reason] : order) {
            auto s = at(day(2015, 6, 1));
            s.roles = role;
            QCOMPARE(score(s).reason, reason);
            QVERIFY(score(s).score < previous);
            previous = score(s).score;
        }
        auto several = at(day(2015, 6, 1));
        several.roles = CacheImportance::Face | CacheImportance::MemoryCover;
        QCOMPARE(score(several).reason, R::MemoryCover);
        CacheImportance::Signals undated;
        undated.roles = CacheImportance::Cover;
        QCOMPARE(score(undated).reason, R::Cover);
        auto memory = at(day(2019, 11, 24));
        memory.roles = CacheImportance::MemoryCover;
        QCOMPARE(score(memory).reason, R::OnThisDay);
    }

    void tiersAreQuartersOfTheScore()
    {
        QCOMPARE(CacheImportance::tier(0), quint8(0));
        QCOMPARE(CacheImportance::tier(0.01), quint8(1));
        QCOMPARE(CacheImportance::tier(0.25), quint8(1));
        QCOMPARE(CacheImportance::tier(0.26), quint8(2));
        QCOMPARE(CacheImportance::tier(0.5), quint8(2));
        QCOMPARE(CacheImportance::tier(0.7), quint8(3));
        QCOMPARE(CacheImportance::tier(1), quint8(4));
    }

    void poolsShareTheLimit()
    {
        const CachePoolBudgets budgets(qint64(2) * 1024 * 1024 * 1024);
        QCOMPARE(budgets.large, CachePoolBudgets::largeCap);
        QCOMPARE(budgets.thumbnails + budgets.screen + budgets.large, budgets.total);
        QVERIFY(qAbs(budgets.thumbnails - budgets.screen) <= 1);
        QCOMPARE(CachePoolBudgets(1000).large, qint64(150));
        QCOMPARE(cachePoolForBucket(64), CachePool::Thumbnails);
        QCOMPARE(cachePoolForBucket(256), CachePool::Thumbnails);
        QCOMPARE(cachePoolForBucket(1024), CachePool::Screen);
        QCOMPARE(cachePoolForBucket(2048), CachePool::Screen);
        QCOMPARE(cachePoolForBucket(4096), CachePool::Large);
    }

    void belowTheLimitNothingGoes()
    {
        const auto plan = CacheEviction::plan({file(100, 10), file(100, 20, CachePool::Screen)}, CachePoolBudgets(1000));
        QVERIFY(plan.removals.empty());
        QCOMPARE(plan.remaining, qint64(200));
    }

    /// The bug of a single LRU: zooming into a few photos (4096 px, large and newest) pushed out hundreds of thumbnails.
    void largePreviewsCannotPushOutThumbnails()
    {
        std::vector<CacheEviction::File> files;
        for (int i = 0; i < 8; ++i)
            files.push_back(file(100, 1000 + i));
        for (int i = 0; i < 4; ++i)
            files.push_back(file(300, i, CachePool::Large));
        const auto plan = CacheEviction::plan(files, CachePoolBudgets(2000));
        QCOMPARE(std::set<int>(plan.removals.begin(), plan.removals.end()), (std::set<int>{9, 10, 11}));
        QCOMPARE(plan.remaining, qint64(1100));
    }

    void thePoolFurthestOverItsShareGivesBack()
    {
        std::vector<CacheEviction::File> files;
        for (int i = 0; i < 4; ++i)
            files.push_back(file(100, 100 + i));
        for (int i = 0; i < 8; ++i)
            files.push_back(file(100, i, CachePool::Screen));
        const auto plan = CacheEviction::plan(files, CachePoolBudgets(1000));
        QCOMPARE(plan.remaining, qint64(1000));
        QCOMPARE(plan.removals, (std::vector<int>{11, 10}));
    }

    void aPoolMayUseRoomTheOtherLeavesFree()
    {
        std::vector<CacheEviction::File> files;
        for (int i = 0; i < 9; ++i)
            files.push_back(file(100, i, CachePool::Screen));
        QVERIFY(CacheEviction::plan(files, CachePoolBudgets(1000)).removals.empty());
    }

    void leastImportantFirstThenLeastRecentlyUsed()
    {
        const std::vector<CacheEviction::File> files = {file(100, 10, CachePool::Thumbnails, 4), file(100, 1, CachePool::Thumbnails, 0),
                                                        file(100, 5, CachePool::Thumbnails, 0), file(100, 50, CachePool::Thumbnails, 2),
                                                        file(100, 2, CachePool::Thumbnails, 2)};
        QCOMPARE(CacheEviction::plan(files, CachePoolBudgets(200)).removals, (std::vector<int>{2, 1, 3}));
    }

    void keptFilesCountButStayAndExemptOnesDoNotCount()
    {
        const std::vector<CacheEviction::File> files = {file(500, 100, CachePool::Thumbnails, 0, true),
                                                        file(5000, 200, CachePool::Thumbnails, 0, false, true), file(100, 1),
                                                        file(100, 2)};
        const auto plan = CacheEviction::plan(files, CachePoolBudgets(550));
        QCOMPARE(plan.removals, (std::vector<int>{3, 2}));
        QCOMPARE(plan.remaining, qint64(500));
        QCOMPARE(CacheEviction::plan(files, CachePoolBudgets(0)).removals, (std::vector<int>{3, 2}));
    }

    void aHundredThousandFilesArePlannedQuickly()
    {
        std::vector<CacheEviction::File> files;
        files.reserve(100'000);
        qint64 total = 0;
        for (int index = 0; index < 100'000; ++index) {
            const CachePool pool = index % 10 == 0 ? CachePool::Large : (index % 3 == 0 ? CachePool::Screen : CachePool::Thumbnails);
            files.push_back(file(20'000 + index % 7 * 1000, double(qint64(index) * 37 % 100'000), pool, quint8(index % 5)));
            total += files.back().size;
        }
        ThreadCpuTimer timer;
        timer.start();
        const auto plan = CacheEviction::plan(files, CachePoolBudgets(total / 2));
        const qint64 elapsed = timer.elapsed();
        qInfo("100 000 files planned in %lld ms", elapsed);
        QVERIFY(plan.remaining <= total / 2);
        QVERIFY(elapsed < 2000);
        std::vector<bool> removed(files.size());
        for (const int i : plan.removals)
            removed[size_t(i)] = true;
        for (int pool = 0; pool < cachePoolCount; ++pool) {
            quint8 maxRemoved = 0;
            for (const int i : plan.removals)
                if (int(files[size_t(i)].pool) == pool)
                    maxRemoved = std::max(maxRemoved, files[size_t(i)].tier);
            for (size_t i = 0; i < files.size(); ++i)
                QVERIFY(removed[i] || int(files[i].pool) != pool || files[i].tier >= maxRemoved);
        }
    }

    void memoryPressure_data()
    {
        QTest::addColumn<int>("level");
        QTest::addColumn<qint64>("limit");
        QTest::addColumn<bool>("withFocus");
        QTest::addColumn<QList<int>>("kept");
        QTest::newRow("warning keeps what is on screen") << 0 << qint64(6'000'000) << true << QList<int>{0, 1, 2, 3, 5, 6, 8};
        QTest::newRow("critical keeps less") << 1 << qint64(7'000'000) << true << QList<int>{1, 3, 5, 8};
        QTest::newRow("without a viewer only tiles stay") << 0 << qint64(100'000'000) << false << QList<int>{3, 5, 6, 7, 8};
    }

    void memoryPressure()
    {
        QFETCH(int, level);
        QFETCH(qint64, limit);
        QFETCH(bool, withFocus);
        QFETCH(QList<int>, kept);
        using E = MemoryPressurePolicy::Entry;
        const std::vector<E> entries = {{1, 4096, 64'000'000}, {1, 1024, 4'000'000}, {2, 1024, 4'000'000}, {2, 256, 250'000},
                                        {3, 1024, 4'000'000},  {4, 400, 640'000},    {5, 400, 640'000},    {6, 400, 640'000},
                                        {7, 256, 250'000},     {8, 2048, 16'000'000}};
        MemoryPressurePolicy::Focus focus;
        QSet<qint64> protectedIds;
        if (withFocus) {
            focus.current = 1;
            focus.neighbours = {2};
            protectedIds = {7, 8};
        }
        const auto survivors = MemoryPressurePolicy::survivors(
            entries, level == 0 ? MemoryPressurePolicy::Level::Warning : MemoryPressurePolicy::Level::Critical, limit, protectedIds, focus);
        QList<int> result;
        for (int i = 0; i < int(survivors.size()); ++i)
            if (survivors[size_t(i)])
                result.append(i);
        QCOMPARE(result, kept);
    }

    void defaultLimit()
    {
        constexpr qint64 gb = qint64(1024) * 1024 * 1024;
        QCOMPARE(defaultPreviewCacheLimit(-1), 2 * gb);
        QCOMPARE(defaultPreviewCacheLimit(40 * gb), 2 * gb);
        QCOMPARE(defaultPreviewCacheLimit(1 * gb), qint64(512) * 1024 * 1024);
        QCOMPARE(defaultPreviewCacheLimit(1000 * gb), 4 * gb);
    }
};

QTEST_GUILESS_MAIN(TestCache)
#include "test_cache.moc"
