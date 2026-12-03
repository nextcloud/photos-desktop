// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Weekly photo prompts and family-library suggestions (Apple §16.7.2, §16.7.3), and the family decisions kept in the
// account database. Cases ported from photos-apple: PhotosDomainTests/FamilyTests.swift (WeeklyPromptTests,
// FamilySuggestionTests), PhotosStoreTests/FamilyStoreTests.swift.

#include "domain/FamilySuggestions.h"
#include "domain/PromptWeeks.h"
#include "store/AccountStore.h"
#include "store/FamilyStore.h"

#include <QSet>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

namespace {

/// Weeks that start on Monday, in UTC (German region).
CalendarContext monday()
{
    return CalendarContext{QTimeZone::UTC, QLocale(QLocale::German, QLocale::Germany)};
}

CalendarContext utc()
{
    return CalendarContext{QTimeZone::UTC, QLocale(QLocale::English, QLocale::UnitedStates)};
}

QDateTime day(int y, int m, int d, int h = 12)
{
    return QDateTime(QDate(y, m, d), QTime(h, 0), QTimeZone::UTC);
}

MediaItem photo(qint64 id, const QDateTime &date, std::optional<double> lat = {}, std::optional<double> lon = {},
                const QString &place = {}, const QString &name = u"IMG.jpg"_s)
{
    MediaItem item;
    item.fileId = id;
    item.path = u"/Photos/%1.jpg"_s.arg(id);
    item.name = name;
    item.mimeType = u"image/jpeg"_s;
    item.capturedAt = double(date.toSecsSinceEpoch());
    item.modifiedAt = *item.capturedAt;
    item.latitude = lat;
    item.longitude = lon;
    item.place = place;
    return item;
}

const QSet<QString> members{u"Anna"_s, u"Ben"_s};

} // namespace

class TestFamily : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void everyDayOfAWeekHasTheSamePrompt()
    {
        const auto mondayDate = day(2026, 11, 23);
        const auto prompt = PromptWeeks::prompt(mondayDate, monday());
        for (int offset = 0; offset < 7; ++offset)
            QVERIFY(PromptWeeks::prompt(mondayDate.addDays(offset), monday()) == prompt);
        QCOMPARE(prompt.weekStart, QDateTime(QDate(2026, 11, 23), QTime(0, 0), QTimeZone::UTC));
        const auto next = PromptWeeks::prompt(day(2026, 11, 30), monday());
        QCOMPARE(next.index, prompt.index + 1);
        QVERIFY(!(next.theme == prompt.theme));
    }

    void themesAreUniqueAndCycleThroughTheYear()
    {
        const auto themes = PromptWeeks::themes();
        QCOMPARE(themes.size(), size_t(52));
        QSet<QString> ids;
        for (const auto &theme : themes) {
            ids.insert(theme.id);
            QVERIFY(!theme.title.isEmpty() && !theme.hint.isEmpty());
        }
        QCOMPARE(ids.size(), 52);
        const auto first = PromptWeeks::prompt(day(2025, 3, 5), monday());
        const auto yearLater = PromptWeeks::prompt(day(2025, 3, 5).addDays(7 * 52), monday());
        QVERIFY(first.theme == yearLater.theme);
        QCOMPARE(PromptWeeks::prompt(day(2024, 1, 3), monday()).index, 0);
        QVERIFY(PromptWeeks::prompt(day(2023, 6, 1), monday()).index < 0); // weeks before the epoch work too
        QCOMPARE(PromptWeeks::prompt(day(2024, 1, 3), monday()).theme.id, u"reflections"_s);
    }

    void weeksFollowTheRegionsFirstDay()
    {
        // In the US weeks start on Sunday: Sunday 29 November 2026 is the first day of a new week there, the last of
        // the week in Germany.
        const auto us = PromptWeeks::prompt(day(2026, 11, 29), utc());
        const auto de = PromptWeeks::prompt(day(2026, 11, 29), monday());
        QCOMPARE(us.weekStart.date(), QDate(2026, 11, 29));
        QCOMPARE(de.weekStart.date(), QDate(2026, 11, 23));
    }

    void daylightSavingDoesNotSkipAWeek()
    {
        const CalendarContext berlin{QTimeZone("Europe/Berlin"), QLocale(QLocale::German, QLocale::Germany)};
        const QTimeZone zone("Europe/Berlin");
        const auto before = PromptWeeks::prompt(QDateTime(QDate(2026, 3, 25), QTime(12, 0), zone), berlin);
        const auto after = PromptWeeks::prompt(QDateTime(QDate(2026, 4, 1), QTime(12, 0), zone), berlin);
        QCOMPARE(after.index, before.index + 1);
    }

    void historyGoesBackToWhenPromptsWereTurnedOn()
    {
        const auto now = day(2026, 11, 25);
        const auto history = PromptWeeks::history(day(2026, 11, 4), now, 52, monday());
        QCOMPARE(history.size(), size_t(3));
        const auto current = PromptWeeks::prompt(now, monday());
        QCOMPARE(history[0].index, current.index - 1);
        QCOMPARE(history[1].index, current.index - 2);
        QCOMPARE(history[2].index, current.index - 3);
        QVERIFY(PromptWeeks::history(now, now, 52, monday()).empty()); // the current week is not history
        QCOMPARE(PromptWeeks::history(day(2020, 1, 1), now, 10, monday()).size(), size_t(10));
    }

    void remindersComeOnTheSixthDayAndSkipAWeekThatIsDone()
    {
        const auto wednesday = day(2026, 11, 25);
        const auto reminders = PromptWeeks::reminders(wednesday, 3, false, 600, monday());
        QCOMPARE(reminders.size(), size_t(3));
        QCOMPARE(reminders.front().date.date().dayOfWeek(), 6); // Saturday
        QCOMPARE(reminders.front().date.time().hour(), 10);
        const auto done = PromptWeeks::reminders(wednesday, 3, true, 600, monday());
        QCOMPARE(done.size(), size_t(2));
        QCOMPARE(done.front().prompt.index, reminders.front().prompt.index + 1);
        QVERIFY(PromptWeeks::reminders(day(2026, 11, 29), 1, false, 600, monday()).empty()); // Saturday has passed
    }

    void albumNameNamesTheTheme()
    {
        const auto prompt = PromptWeeks::prompt(day(2024, 1, 3), monday());
        QVERIFY(prompt.albumName().contains(prompt.theme.title));
        QVERIFY(prompt.albumName() != prompt.theme.title);
        QCOMPARE(prompt.albumName(), u"Prompt: Reflections"_s); // the Apple app's English album name
    }

    void photosWithFamilyMembersAreGroupedByMonth()
    {
        const std::vector<FamilyCandidate> candidates{
            {photo(1, day(2026, 10, 3)), {u"Anna"_s}},
            {photo(2, day(2026, 10, 20)), {u"Ben"_s, u"Carl"_s}},
            {photo(3, day(2026, 9, 1)), {u"Anna"_s}},
            {photo(4, day(2026, 10, 5)), {u"Carl"_s}},
            {photo(5, day(2026, 10, 6)), {}},
        };
        const auto result = FamilySuggestions::suggestions(candidates, members, {}, {}, utc());
        QCOMPARE(result.size(), size_t(2));
        const auto &october = result.front();
        QCOMPARE(october.fileIds, (QList<qint64>{2, 1})); // newest first
        QCOMPARE(october.reason, FamilySuggestion::Reason::People);
        QCOMPARE(october.names, (QStringList{u"Anna"_s, u"Ben"_s}));
        QCOMPARE(october.date, QDateTime(QDate(2026, 10, 1), QTime(0, 0), QTimeZone::UTC));
        QCOMPARE(result[1].fileIds, QList<qint64>{3});
    }

    void photosFromADayAndPlaceTheFamilyFolderHasAreSuggested()
    {
        const auto party = day(2026, 7, 4, 15);
        FamilyFolderMoment moment;
        moment.timestamp = double(party.toSecsSinceEpoch());
        moment.coordinate = GeoCoordinate{52.52, 13.405};
        const std::vector<FamilyCandidate> candidates{
            {photo(1, day(2026, 7, 4, 18), 52.521, 13.406), {}}, // 150 m away, same day
            {photo(2, day(2026, 7, 4, 9), 48.14, 11.58), {}},    // same day, Munich
            {photo(3, day(2026, 7, 4, 10)), {}},                 // same day, no location
            {photo(4, day(2026, 7, 5), 52.52, 13.405), {}},      // next day
        };
        const auto result = FamilySuggestions::suggestions(candidates, members, {moment}, {}, utc());
        QCOMPARE(result.size(), size_t(1));
        QCOMPARE(result.front().fileIds, QList<qint64>{1});
        QCOMPARE(result.front().reason, FamilySuggestion::Reason::SharedDay);
        QCOMPARE(result.front().date, QDateTime(QDate(2026, 7, 4), QTime(0, 0), QTimeZone::UTC));
        QVERIFY(result.front().place.isEmpty());
    }

    void samePlaceNameCountsWithoutCoordinates()
    {
        FamilyFolderMoment moment;
        moment.timestamp = double(day(2026, 8, 1).toSecsSinceEpoch());
        moment.place = u"Lisbon"_s;
        const auto result = FamilySuggestions::suggestions({{photo(7, day(2026, 8, 1, 20), {}, {}, u"lisbon"_s), {}}}, {},
                                                           {moment}, {}, utc());
        QCOMPARE(result.size(), size_t(1));
        QCOMPARE(result.front().fileIds, QList<qint64>{7});
        QCOMPARE(result.front().place, u"lisbon"_s);
    }

    void decidedScreenshotsAndArchivedNeverComeBack()
    {
        auto archived = photo(3, day(2026, 10, 3));
        archived.isArchived = true;
        const std::vector<FamilyCandidate> candidates{
            {photo(1, day(2026, 10, 3)), {u"Anna"_s}},
            {photo(2, day(2026, 10, 3), {}, {}, {}, u"Screenshot 2026-10-03 at 10.00.00.png"_s), {u"Anna"_s}},
            {archived, {u"Anna"_s}},
        };
        QVERIFY(FamilySuggestions::suggestions(candidates, members, {}, {1}, utc()).empty());
    }

    void largeGroupsAreSplit()
    {
        std::vector<FamilyCandidate> candidates;
        for (int i = 1; i <= 450; ++i)
            candidates.push_back({photo(i, day(2026, 10, 1).addSecs(i * 60)), {u"Anna"_s}});
        const auto result = FamilySuggestions::suggestions(candidates, members, {}, {}, utc());
        QCOMPARE(result.size(), size_t(3));
        QCOMPARE(result[0].fileIds.size(), 200);
        QCOMPARE(result[1].fileIds.size(), 200);
        QCOMPARE(result[2].fileIds.size(), 50);
        QCOMPARE(result[0].id(), result[2].id()); // the parts of one month share the month's id
        QCOMPARE(result[0].fileIds.first(), qint64(450));
    }

    void decisionsAreRememberedAndForgotten()
    {
        QTemporaryDir dir;
        store::AccountStore account(dir.filePath(u"account.sqlite"_s));
        account.migrate();
        store::FamilyStore family(account);
        QVERIFY(family.decidedFileIds().isEmpty());
        family.record(store::FamilyStore::Decision::Moved, {1, 2});
        family.record(store::FamilyStore::Decision::Dismissed, {3});
        family.record(store::FamilyStore::Decision::Copied, {2}); // the latest decision wins
        QCOMPARE(family.decidedFileIds(), (QSet<qint64>{1, 2, 3}));
        QCOMPARE(family.decisionCount(store::FamilyStore::Decision::Copied), 1);
        QCOMPARE(family.decisionCount(store::FamilyStore::Decision::Moved), 1);
        family.forgetDismissed();
        QCOMPARE(family.decidedFileIds(), (QSet<qint64>{1, 2}));
        family.forgetDecisions();
        QVERIFY(family.decidedFileIds().isEmpty());
    }

    void candidatesAreOwnPhotosOutsideTheFamilyFolder()
    {
        QTemporaryDir dir;
        store::AccountStore account(dir.filePath(u"account.sqlite"_s));
        account.migrate();
        auto own = photo(1, day(2026, 10, 3));
        auto inFamily = photo(2, day(2026, 10, 3));
        inFamily.path = u"/Family/2.jpg"_s;
        auto shared = photo(3, day(2026, 10, 3));
        shared.mountType = u"shared"_s;
        auto otherDay = photo(4, day(2026, 9, 3));
        account.upsert({own, inFamily, shared, otherDay});
        store::FamilyStore family(account);
        const auto dayStart = day(2026, 10, 3, 0);
        const auto candidates = family.candidates({}, {{dayStart, dayStart.addDays(1)}}, u"/Family"_s, {});
        QCOMPARE(candidates.size(), size_t(1));
        QCOMPARE(candidates.front().item.fileId, qint64(1));
        const auto week = family.photosTaken(day(2026, 9, 1, 0), day(2026, 11, 1, 0), {});
        QCOMPARE(week.size(), size_t(3)); // own photos of either day, the family folder's included (it is own storage)
    }
};

QTEST_GUILESS_MAIN(TestFamily)
#include "test_family.moc"
