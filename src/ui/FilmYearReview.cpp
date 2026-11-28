// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FilmYearReview.h"

#include "domain/FilmThroughYears.h"
#include "domain/FilmYearReview.h"
#include "domain/Memories.h"
#include "store/AccountStore.h"
#include "ui/Models.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QRectF>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QThreadStorage>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcFilmYears, "ncp.ui.film.years")

using namespace Qt::StringLiterals;
using namespace ncp::domain;

namespace ncp::ui {

namespace {

store::AccountStore &yearReader(const QString &path)
{
    static QThreadStorage<QHash<QString, store::AccountStore *>> storage;
    auto &map = storage.localData();
    auto *found = map.value(path);
    if (!found) {
        found = new store::AccountStore(path, store::Database::Mode::ReadOnly);
        map.insert(path, found);
    }
    return *found;
}

struct Preview
{
    QString etag;
    QString mimeType;
    bool hasPreview = true;
};

struct Result
{
    QVariantList years;
    QHash<int, QVariantList> cards;
    QHash<int, QVariantMap> recaps;
    QVariantList people;
};

Result compute(const QString &path)
{
    Result result;
    auto &db = yearReader(path).db();
    std::vector<YearReviewItem> items;
    std::vector<MemoryItem> memoryItems;
    QHash<qint64, Preview> previews;
    {
        auto s = db.prepare(u"SELECT fileId, coalesce(capturedAt, modifiedAt), kind, isFavorite, latitude, longitude, place, "
                            u"placeCountry, etag, mimeType, hasPreview FROM media WHERE isLivePhotoVideo = 0 AND isArchived = 0"_s);
        while (s.step()) {
            YearReviewItem item;
            item.fileId = s.int64(0);
            item.date = s.real(1);
            item.isVideo = s.text(2) == u"video";
            item.isFavorite = s.boolean(3);
            item.location = filmGeoPoint(s.optReal(4), s.optReal(5));
            item.place = s.text(6);
            item.country = s.text(7);
            previews.insert(item.fileId, {s.text(8), s.text(9), s.boolean(10)});
            memoryItems.push_back({item.fileId, item.date, item.isFavorite, item.place});
            items.push_back(std::move(item));
        }
    }
    // Named people per photo (Recognize's unnamed clusters are named by a number and left out).
    QHash<qint64, QStringList> peopleOf;
    {
        auto s = db.prepare(u"SELECT fileId, person FROM personItem"_s);
        while (s.step())
            peopleOf[s.int64(0)].append(s.text(1));
    }
    for (auto &item : items)
        item.people = peopleOf.value(item.fileId);

    auto url = [&](qint64 fileId, int bucket = 1024) {
        const Preview p = previews.value(fileId);
        return previewUrl(fileId, p.etag, bucket, p.mimeType, {}, p.hasPreview);
    };
    auto urls = [&](const QList<qint64> &ids) {
        QVariantList list;
        for (const qint64 id : ids)
            list.append(url(id, 512));
        return list;
    };

    const CalendarContext calendar;
    QHash<int, int> perYear;
    for (const auto &item : items)
        perYear[calendar.year(calendar.fromSeconds(item.date))] += 1;
    QList<int> years = perYear.keys();
    std::sort(years.begin(), years.end(), std::greater<int>());
    for (const int year : years) {
        if (perYear.value(year) < YearInReview::minimumItems || year <= 0)
            continue;
        const YearInReview review(year, items, {}, calendar);
        result.years.append(QVariantMap{{u"year"_s, year},
                                        {u"photos"_s, review.photos},
                                        {u"videos"_s, review.videos},
                                        {u"cover"_s, review.cover ? url(*review.cover) : QString()}});
        QVariantList cards;
        for (const auto card : review.cards()) {
            QVariantMap c{{u"kind"_s, YearInReview::cardName(card)}, {u"year"_s, year}};
            switch (card) {
            case YearInReview::Card::Intro:
                c.insert(u"photos"_s, review.photos);
                c.insert(u"videos"_s, review.videos);
                c.insert(u"pictures"_s, urls(review.bestOf));
                break;
            case YearInReview::Card::BusiestDay:
                c.insert(u"count"_s, review.busiestDay->count);
                c.insert(u"date"_s, DateText::dayLabel(review.busiestDay->date, calendar));
                c.insert(u"cover"_s, url(review.busiestDay->cover));
                break;
            case YearInReview::Card::TopMonth: {
                c.insert(u"count"_s, review.topMonth->count);
                c.insert(u"month"_s, calendar.locale.standaloneMonthName(review.topMonth->month));
                QVariantList months;
                for (const int n : review.months)
                    months.append(n);
                c.insert(u"months"_s, months);
                c.insert(u"activeDays"_s, review.activeDays);
                break;
            }
            case YearInReview::Card::Streak:
                c.insert(u"days"_s, review.longestStreak->days);
                c.insert(u"range"_s, DateRangeLabel::string(review.longestStreak->start, review.longestStreak->end, calendar));
                break;
            case YearInReview::Card::Travel:
                c.insert(u"places"_s, review.travel.places.size());
                c.insert(u"placeNames"_s, QStringList(review.travel.places.mid(0, 4)).join(u", "_s));
                c.insert(u"countries"_s, review.travel.countries.size());
                c.insert(u"kilometres"_s, qRound(review.travel.kilometres));
                break;
            case YearInReview::Card::People: {
                QVariantList people;
                for (const auto &person : review.people)
                    people.append(QVariantMap{{u"name"_s, person.name}, {u"count"_s, person.count}, {u"cover"_s, url(person.cover, 512)}});
                c.insert(u"people"_s, people);
                break;
            }
            case YearInReview::Card::Pets:
                c.insert(u"name"_s, review.pets.first().name);
                c.insert(u"count"_s, review.pets.first().count);
                c.insert(u"cover"_s, url(review.pets.first().cover));
                break;
            case YearInReview::Card::FirstSnow:
            case YearInReview::Card::FirstBeach: {
                const auto &first = card == YearInReview::Card::FirstSnow ? *review.firstSnow : *review.firstBeach;
                c.insert(u"date"_s, DateText::dayLabel(calendar.fromSeconds(first.date), calendar));
                c.insert(u"cover"_s, url(first.fileId));
                break;
            }
            case YearInReview::Card::Favorites: {
                c.insert(u"count"_s, review.favorites);
                QList<qint64> favourites;
                for (const auto &item : items) {
                    if (item.isFavorite && !item.isVideo && calendar.year(calendar.fromSeconds(item.date)) == year && favourites.size() < 4)
                        favourites.append(item.fileId);
                }
                c.insert(u"pictures"_s, urls(favourites));
                break;
            }
            case YearInReview::Card::BestOf: c.insert(u"pictures"_s, urls(review.bestOf)); break;
            }
            cards.append(c);
        }
        result.cards.insert(year, cards);
        if (const auto recap = Memories::yearRecap(memoryItems, year, calendar)) {
            QStringList ids;
            for (const qint64 id : recap->items)
                ids.append(QString::number(id));
            result.recaps.insert(year, QVariantMap{{u"memoryId"_s, recap->id},
                                                   {u"title"_s, recap->title},
                                                   {u"subtitle"_s, Memories::dateLine(*recap, calendar).value_or(QString())},
                                                   {u"kind"_s, recap->kindName()},
                                                   {u"cover"_s, recap->cover},
                                                   {u"fileIds"_s, ids.join(u',')}});
        }
    }

    // Through the years: named people with at least six photos, at most 12, most photographed first.
    auto s = db.prepare(u"SELECT p.name, p.coverFileId, p.coverBox, count(i.fileId) AS n FROM person p "
                        u"JOIN personItem i ON i.person = p.name GROUP BY p.name HAVING n >= 6 ORDER BY n DESC, p.name"_s);
    while (s.step() && result.people.size() < 12) {
        const QString name = s.text(0);
        bool numeric = false;
        name.toLongLong(&numeric);
        if (name.isEmpty() || numeric)
            continue;
        const qint64 cover = s.isNull(1) ? 0 : s.int64(1);
        const auto array = QJsonDocument::fromJson(s.text(2).toUtf8()).array();
        const QRectF box = array.size() == 4 ? QRectF(array[0].toDouble(), array[1].toDouble(), array[2].toDouble(), array[3].toDouble()) : QRectF();
        result.people.append(QVariantMap{{u"name"_s, name}, {u"count"_s, s.integer(3)}, {u"fileId"_s, cover},
                                         {u"etag"_s, previews.value(cover).etag}, {u"box"_s, box}});
    }
    return result;
}

} // namespace

FilmYearReviewModel::FilmYearReviewModel(QObject *parent)
    : QObject(parent)
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &FilmYearReviewModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && (tables.contains(u"media"_s) || tables.contains(u"person"_s)))
                    m_debounce.start(m_loaded ? 5000 : 500);
            });
}

void FilmYearReviewModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void FilmYearReviewModel::setYear(int year)
{
    if (m_year == year)
        return;
    m_year = year;
    Q_EMIT yearChanged();
}

int FilmYearReviewModel::seasonalYear() const
{
    return YearInReview::seasonalYear(QDateTime::currentDateTime()).value_or(0);
}

void FilmYearReviewModel::reload()
{
    if (!m_session)
        return;
    const auto generation = ++m_generation;
    QtConcurrent::run([path = m_session->databasePath()] {
        try {
            return compute(path);
        } catch (const store::SqlError &error) {
            qCWarning(lcFilmYears) << "year in review:" << error.message();
            return Result{};
        }
    }).then(this, [this, generation](Result result) {
        if (generation != m_generation)
            return;
        m_years = std::move(result.years);
        m_cards = std::move(result.cards);
        m_recaps = std::move(result.recaps);
        m_people = std::move(result.people);
        m_loaded = true;
        Q_EMIT loadedChanged();
        Q_EMIT yearChanged();
    });
}

} // namespace ncp::ui
