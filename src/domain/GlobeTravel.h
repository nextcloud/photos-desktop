// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Where the user has been, from the geotagged photos of the library (Apple §15.6, Apple TG-1): visits, places, home,
// trips and countries, with stats such as "37 countries · 412 000 km". Built on the device from a few columns of the
// index; a value, so any screen (the travel globe, a year in review) can build it and ask it for a year.
//
// - A visit is a run of consecutive photos within `visitRadius` of where it started, without a gap of more than
//   `visitGap`.
// - A place is all visits within `placeRadius` of each other (the largest visit seeds it), named after the server's
//   most frequent place name of its photos.
// - Home is the place photographed on the most different days; everything within `homeRadius` of it counts as home.
// - A trip is a run of visits away from home, ended by a visit at home or a gap of more than `tripGap`. Its path goes
//   from home through its visits and back home; the distance travelled is the length of these paths.
// - A visit's country is the server's country code of most of its photos, else that of its place.
//
// Ported from photos-apple: PhotosDomain/Travel.swift.

#pragma once

#include "DateText.h"
#include "GlobeGeo.h"

#include <QHash>
#include <QList>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain {

class GlobeTravel
{
public:
    struct Visit
    {
        int id = 0;
        GeoCoordinate coordinate;
        double start = 0;
        double end = 0;
        /// Oldest first.
        QList<qint64> items;
        qint64 cover = 0;
        QString placeName;
        QString countryCode;
        /// Index into `places`.
        int place = 0;
        bool operator==(const Visit &) const = default;
    };

    struct Place
    {
        int id = 0;
        GeoCoordinate coordinate;
        QString name;
        QString countryCode;
        /// Indexes into `visits`, oldest first.
        QList<int> visits;
        int itemCount = 0;
        qint64 cover = 0;
        double firstVisit = 0;
        double lastVisit = 0;
        bool operator==(const Place &) const = default;
    };

    struct Trip
    {
        int id = 0;
        double start = 0;
        double end = 0;
        /// Indexes into `visits`, in time order.
        QList<int> visits;
        /// Home, the visits, home again (without home when there is none).
        std::vector<GeoCoordinate> path;
        /// Length of `path` in metres.
        double distance = 0;
        int itemCount = 0;
        qint64 cover = 0;
        /// The places' names in order of the photos taken there, most first; empty when none has one.
        QStringList placeNames;
        /// The places along `path` (indexes into `places`): home, the visits' places, home.
        QList<int> stops;
        bool operator==(const Trip &) const = default;
    };

    struct Country
    {
        /// ISO 3166-1 alpha-2.
        QString code;
        double firstVisit = 0;
        double lastVisit = 0;
        /// Years with visits, oldest first.
        QList<int> years;
        int itemCount = 0;
        /// Indexes into `places`.
        QList<int> places;
        qint64 cover = 0;
    };

    struct Stats
    {
        int countries = 0;
        int places = 0;
        int trips = 0;
        /// Metres along the trips' paths.
        double distance = 0;
        int items = 0;
        /// The place farthest from home, and how far (metres).
        std::optional<std::pair<int, double>> farthest;
    };

    /// A flight (or drive) between two places, however often it was made: what the globe draws, once per pair.
    struct Leg
    {
        /// Indexes into `places`, the smaller first.
        int from = 0;
        int to = 0;
        /// How many trips travelled it (either way; there and back again counts once).
        int count = 1;
        /// When it was last travelled (the start of the latest trip with it).
        double latest = 0;
        QString id() const { return QString::number(from) + u'-' + QString::number(to); }
    };

    static constexpr double visitRadius = 25'000.0;
    static constexpr double visitGap = 2 * 86'400.0;
    static constexpr double placeRadius = 25'000.0;
    static constexpr double homeRadius = 50'000.0;
    static constexpr double tripGap = 4 * 86'400.0;
    /// Countries of the world as most people count them (UN members), for "12 % of the world".
    static constexpr int worldCountries = 195;

    /// An empty history.
    explicit GlobeTravel(const CalendarContext &calendar = {});
    /// Builds the history of some geotagged photos (in any order; invalid coordinates are left out).
    explicit GlobeTravel(const std::vector<LocatedItem> &items, const CalendarContext &calendar = {});

    const std::vector<Visit> &visits() const { return m_visits; }
    const std::vector<Place> &places() const { return m_places; }
    const std::vector<Trip> &trips() const { return m_trips; }
    /// Index into `places`.
    std::optional<int> home() const { return m_home; }

    /// Years with photos, newest first (the year filter).
    QList<int> years() const;
    /// The trips of a year (those that started or ended in it), all without a year.
    std::vector<Trip> trips(std::optional<int> year) const;
    std::vector<Visit> visits(std::optional<int> year) const;
    /// The places visited in a year, most photos first.
    std::vector<Place> places(std::optional<int> year) const;
    /// The different legs of the trips of a year, oldest last use first. Legs within one place are left out.
    std::vector<Leg> legs(std::optional<int> year = std::nullopt) const;
    /// A visit's country: its photos' (from the server), else its place's.
    QString countryCode(const Visit &visit) const;
    /// The countries visited in a year, in order of the first visit.
    std::vector<Country> countries(std::optional<int> year = std::nullopt) const;
    /// The places without a country, largest first: what reverse geocoding would have to look up.
    std::vector<Place> placesWithoutCountry() const;
    /// The history with countries found elsewhere for places the server knows none for.
    GlobeTravel assigningCountries(const QHash<int, QString> &codes) const;
    Stats stats(std::optional<int> year = std::nullopt) const;
    /// The photos of a place (in a year), oldest first.
    QList<qint64> itemsOfPlace(int place, std::optional<int> year = std::nullopt) const;
    QList<qint64> itemsOfTrip(const Trip &trip) const;
    QList<qint64> itemsInCountry(const QString &code, std::optional<int> year = std::nullopt) const;

    /// The flag of a country code ("PT" → 🇵🇹), empty for codes that are not two letters.
    static QString flag(const QString &code);
    /// The share of the world's countries, 0…1.
    static double worldShare(int countries);

    bool operator==(const GlobeTravel &other) const
    {
        return m_visits == other.m_visits && m_places == other.m_places && m_trips == other.m_trips && m_home == other.m_home;
    }

private:
    bool isIn(std::optional<int> year, double start, double end) const;
    bool isAtHome(const Visit &visit) const;
    void makeTrips();
    int yearOf(double seconds) const;

    std::vector<Visit> m_visits;
    std::vector<Place> m_places;
    std::vector<Trip> m_trips;
    std::optional<int> m_home;
    CalendarContext m_calendar;
};

} // namespace ncp::domain
