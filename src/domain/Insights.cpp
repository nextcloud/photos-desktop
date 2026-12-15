// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/PhotoInsights.swift.

#include "Insights.h"

#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <map>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {

std::optional<QString> first(const QHash<QString, QString> &tags, std::initializer_list<const char16_t *> names)
{
    for (const auto *name : names) {
        const QString value = tags.value(QString::fromUtf16(name)).trimmed();
        if (!value.isEmpty())
            return value;
    }
    return std::nullopt;
}

/// Trims spaces and control characters (cameras pad with both).
QString clean(const QString &text)
{
    qsizetype start = 0, end = text.size();
    auto junk = [](QChar c) { return c.isSpace() || c.category() == QChar::Other_Control || c.isNull(); };
    while (start < end && junk(text[start]))
        ++start;
    while (end > start && junk(text[end - 1]))
        --end;
    return text.mid(start, end - start);
}

const QHash<QString, QString> &brands()
{
    static const QHash<QString, QString> map{
        {u"nikon"_s, u"Nikon"_s},         {u"canon"_s, u"Canon"_s},       {u"sony"_s, u"Sony"_s},
        {u"fujifilm"_s, u"Fujifilm"_s},   {u"fuji"_s, u"Fujifilm"_s},     {u"olympus"_s, u"Olympus"_s},
        {u"om"_s, u"OM System"_s},        {u"panasonic"_s, u"Panasonic"_s}, {u"leica"_s, u"Leica"_s},
        {u"ricoh"_s, u"Ricoh"_s},         {u"pentax"_s, u"Pentax"_s},     {u"samsung"_s, u"Samsung"_s},
        {u"google"_s, u"Google"_s},       {u"huawei"_s, u"Huawei"_s},     {u"xiaomi"_s, u"Xiaomi"_s},
        {u"oneplus"_s, u"OnePlus"_s},     {u"dji"_s, u"DJI"_s},           {u"gopro"_s, u"GoPro"_s},
        {u"hasselblad"_s, u"Hasselblad"_s}, {u"sigma"_s, u"Sigma"_s},     {u"kodak"_s, u"Kodak"_s},
        {u"motorola"_s, u"Motorola"_s},   {u"nokia"_s, u"Nokia"_s},       {u"lg"_s, u"LG"_s},
        {u"htc"_s, u"HTC"_s},             {u"minolta"_s, u"Minolta"_s},   {u"konica"_s, u"Konica Minolta"_s},
        {u"casio"_s, u"Casio"_s},         {u"apple"_s, u"Apple"_s},       {u"phase"_s, u"Phase One"_s},
        {u"blackmagic"_s, u"Blackmagic"_s}, {u"insta360"_s, u"Insta360"_s}, {u"nothing"_s, u"Nothing"_s},
        {u"oppo"_s, u"OPPO"_s},           {u"vivo"_s, u"vivo"_s},         {u"realme"_s, u"realme"_s},
        {u"honor"_s, u"HONOR"_s},
    };
    return map;
}

QString formatNumber(double value)
{
    // 2.8 → "2.8", 8 → "8", 1.0 → "1", 0.95 → "0.95"; with the user's decimal separator ("2,8" in German), no grouping.
    QLocale locale;
    locale.setNumberOptions(locale.numberOptions() | QLocale::OmitGroupSeparator);
    const QString point = locale.decimalPoint();
    QString text = locale.toString(value, 'f', 2);
    if (text.contains(point)) {
        while (text.endsWith(locale.zeroDigit()))
            text.chop(locale.zeroDigit().size());
        if (text.endsWith(point))
            text.chop(point.size());
    }
    return text;
}

} // namespace

bool ExifFacts::hasCameraData() const
{
    return camera || lens || chartFocalLength() || aperture || iso || exposure;
}

bool ExifFacts::isEmpty() const
{
    return *this == ExifFacts();
}

std::optional<double> ExifFacts::number(const QString &input)
{
    const QString raw = input.trimmed();
    if (raw.isEmpty())
        return std::nullopt;
    const auto parts = raw.split(u'/');
    bool ok = false;
    if (parts.size() == 2) {
        const double numerator = parts[0].trimmed().toDouble(&ok);
        if (!ok)
            return std::nullopt;
        const double denominator = parts[1].trimmed().toDouble(&ok);
        if (!ok || denominator == 0)
            return std::nullopt;
        const double value = numerator / denominator;
        return std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
    }
    const double value = raw.toDouble(&ok);
    if (!ok || !std::isfinite(value))
        return std::nullopt;
    return value;
}

std::optional<int> ExifFacts::hourOfExifDate(const QString &raw)
{
    static const QRegularExpression pattern(u"^\\d{4}[:\\-]\\d{2}[:\\-]\\d{2}[ T](\\d{2}):(\\d{2})"_s);
    const auto match = pattern.match(raw);
    if (!match.hasMatch())
        return std::nullopt;
    // Cameras whose clock was never set write "0000:00:00 00:00:00"; that hour means nothing.
    if (raw.startsWith(u"0000"))
        return std::nullopt;
    const int hour = match.captured(1).toInt();
    if (hour >= 24)
        return std::nullopt;
    return hour;
}

std::optional<QString> ExifFacts::cameraName(const QString &rawMake, const QString &rawModel)
{
    const QString make = clean(rawMake);
    QString model = clean(rawModel);
    static const QRegularExpression separators(u"[ ,\\-]"_s);
    const auto makeWords = make.split(separators, Qt::SkipEmptyParts);
    const std::optional<QString> makeWord = makeWords.isEmpty() ? std::nullopt : std::optional<QString>(makeWords.first().toLower());
    const std::optional<QString> brand = makeWord ? std::optional<QString>(brands().value(*makeWord, make)) : std::nullopt;
    if (model.isEmpty()) {
        if (brand && !brand->isEmpty())
            return brand;
        return std::nullopt;
    }
    // A model that repeats the maker: the maker's word becomes its usual spelling ("NIKON D700" → "Nikon D700").
    const auto modelWords = model.split(u' ', Qt::SkipEmptyParts);
    const QString modelWord = modelWords.isEmpty() ? QString() : modelWords.first().toLower();
    const auto known = brands().constFind(modelWord);
    if (known != brands().cend() && (!makeWord || *makeWord == modelWord || brands().value(*makeWord) == *known))
        return *known + model.mid(model.indexOf(modelWords.first()) + modelWords.first().size());
    if (!brand || brand->isEmpty())
        return model;
    // Apple's models name themselves ("iPhone 14 Pro", "iPad Air").
    if (*brand == u"Apple")
        return model;
    if (model.startsWith(*brand, Qt::CaseInsensitive))
        return model;
    if (makeWord && modelWord == *makeWord)
        return model;
    return *brand + u' ' + model;
}

std::optional<QString> ExifFacts::lensName(const QString &raw)
{
    const QString trimmed = clean(raw);
    if (trimmed.size() < 2 || !std::any_of(trimmed.begin(), trimmed.end(), [](QChar c) { return c.isLetterOrNumber(); }))
        return std::nullopt;
    static const QStringList placeholders{u"0"_s, u"----"_s, u"unknown"_s, u"n/a"_s, u"none"_s, u"lens"_s};
    if (placeholders.contains(trimmed.toLower()))
        return std::nullopt;
    if (std::all_of(trimmed.begin(), trimmed.end(), [](QChar c) { return c == u'-' || c == u'0'; }))
        return std::nullopt;
    return trimmed;
}

ExifFacts ExifFacts::parse(const QHash<QString, QString> &tags)
{
    ExifFacts facts;
    facts.camera = cameraName(tags.value(u"Make"_s), tags.value(u"Model"_s));
    if (const QString make = clean(tags.value(u"Make"_s)); !make.isEmpty())
        facts.make = make;
    if (const QString model = clean(tags.value(u"Model"_s)); !model.isEmpty())
        facts.model = model;
    if (const auto lens = first(tags, {u"LensModel", u"UndefinedTag:0xA434", u"UndefinedTag_0xA434", u"Lens"}))
        facts.lens = lensName(*lens);
    if (const auto value = number(tags.value(u"FocalLength"_s)); value && *value > 0.5 && *value < 5000)
        facts.focalLength = value;
    if (const auto raw = first(tags, {u"FocalLengthIn35mmFilm", u"FocalLengthIn35mmFormat"})) {
        if (const auto value = number(*raw); value && *value >= 5 && *value < 5000)
            facts.focalLength35 = value;
    }
    if (const auto value = number(tags.value(u"FNumber"_s)); value && *value >= 0.5 && *value <= 128) {
        facts.aperture = value;
    } else if (const auto apex = number(tags.value(u"ApertureValue"_s)); apex && *apex > -2 && *apex < 20) {
        // APEX: N = 2^(Av/2).
        const double n = std::pow(2.0, *apex / 2);
        if (n >= 0.5 && n <= 128)
            facts.aperture = n;
    }
    if (const auto raw = first(tags, {u"ISOSpeedRatings", u"PhotographicSensitivity", u"ISOSpeed"})) {
        if (const auto value = number(*raw); value && *value >= 1 && *value < 10'000'000)
            facts.iso = int(std::lround(*value));
    }
    if (const auto value = number(tags.value(u"ExposureTime"_s)); value && *value > 0 && *value <= 3600) {
        facts.exposure = value;
    } else if (const auto apex = number(tags.value(u"ShutterSpeedValue"_s)); apex && *apex > -12 && *apex < 20) {
        // APEX: t = 2^-Tv.
        facts.exposure = std::pow(2.0, -*apex);
    }
    if (const auto raw = first(tags, {u"DateTimeOriginal", u"DateTimeDigitized", u"DateTime"}))
        facts.hour = hourOfExifDate(*raw);
    return facts;
}

// MARK: - Scales

StopScale::StopScale(std::vector<double> stops)
    : m_stops(std::move(stops))
{
    std::sort(m_stops.begin(), m_stops.end());
}

int StopScale::index(double value) const
{
    if (value <= 0)
        return 0;
    const double target = std::log(value);
    int best = 0;
    double distance = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < m_stops.size(); ++i) {
        const double current = std::abs(std::log(m_stops[i]) - target);
        if (current < distance) {
            distance = current;
            best = int(i);
        }
    }
    return best;
}

double StopScale::stop(double value) const
{
    return m_stops[size_t(index(value))];
}

std::pair<double, double> StopScale::range(double stop) const
{
    const size_t i = size_t(index(stop));
    const double lower = i == 0 ? 0 : std::sqrt(m_stops[i - 1] * m_stops[i]);
    const double upper = i == m_stops.size() - 1 ? std::numeric_limits<double>::infinity() : std::sqrt(m_stops[i] * m_stops[i + 1]);
    return {lower, upper};
}

const StopScale &StopScale::focalLength()
{
    static const StopScale scale({2, 3, 4, 5, 6, 8, 10, 12, 14, 16, 18, 20, 24, 28, 35, 40, 50, 60, 70, 85, 105, 135, 150,
                                  200, 300, 400, 500, 600, 800, 1200});
    return scale;
}

const StopScale &StopScale::aperture()
{
    static const StopScale scale({0.95, 1.0, 1.1, 1.2, 1.4, 1.6, 1.8, 2, 2.2, 2.5, 2.8, 3.2, 3.5, 4, 4.5, 5, 5.6, 6.3, 7.1, 8,
                                  9, 10, 11, 13, 14, 16, 18, 20, 22, 25, 29, 32, 45, 64});
    return scale;
}

const StopScale &StopScale::iso()
{
    static const StopScale scale({25, 50, 100, 200, 400, 800, 1600, 3200, 6400, 12800, 25600, 51200, 102400});
    return scale;
}

const StopScale &StopScale::shutter()
{
    static const StopScale scale({1.0 / 8000, 1.0 / 4000, 1.0 / 2000, 1.0 / 1000, 1.0 / 500, 1.0 / 250, 1.0 / 125,
                                  1.0 / 60, 1.0 / 30, 1.0 / 15, 1.0 / 8, 1.0 / 4, 1.0 / 2, 1, 2, 4, 8, 15, 30});
    return scale;
}

// MARK: - Filters

bool InsightsFilter::matches(const ExifFacts &facts, const CullMark &mark) const
{
    auto inside = [](std::optional<double> value, const StopScale &scale, double stop) {
        if (!value)
            return false;
        const auto [lower, upper] = scale.range(stop);
        return *value >= lower && *value < upper;
    };
    switch (kind) {
    case Kind::Camera:
        return facts.camera == name;
    case Kind::Lens:
        return facts.lens == name;
    case Kind::FocalLength:
        return inside(facts.chartFocalLength(), StopScale::focalLength(), stop);
    case Kind::Aperture:
        return inside(facts.aperture, StopScale::aperture(), stop);
    case Kind::Iso:
        return inside(facts.iso ? std::optional<double>(*facts.iso) : std::nullopt, StopScale::iso(), stop);
    case Kind::Shutter:
        return inside(facts.exposure, StopScale::shutter(), stop);
    case Kind::Hour:
        return facts.hour == hour;
    case Kind::Keepers:
        if (!PhotoInsights::isKeeper(mark))
            return false;
        if (!name.isEmpty())
            return facts.lens == name;
        return !facts.lens && facts.camera == camera;
    }
    return false;
}

std::optional<InsightsFilter> InsightsFilter::fromString(const QString &text)
{
    const qsizetype colon = text.indexOf(u':');
    if (colon <= 0)
        return std::nullopt;
    const QString kind = text.left(colon);
    const QString value = text.mid(colon + 1);
    InsightsFilter filter;
    bool ok = true;
    if (kind == u"camera") {
        filter.kind = Kind::Camera;
        filter.name = value;
    } else if (kind == u"lens") {
        filter.kind = Kind::Lens;
        filter.name = value;
    } else if (kind == u"focal") {
        filter.kind = Kind::FocalLength;
        filter.stop = value.toDouble(&ok);
    } else if (kind == u"aperture") {
        filter.kind = Kind::Aperture;
        filter.stop = value.toDouble(&ok);
    } else if (kind == u"iso") {
        filter.kind = Kind::Iso;
        filter.stop = value.toDouble(&ok);
    } else if (kind == u"shutter") {
        filter.kind = Kind::Shutter;
        filter.stop = value.toDouble(&ok);
    } else if (kind == u"hour") {
        filter.kind = Kind::Hour;
        filter.hour = value.toInt(&ok);
    } else if (kind == u"keepers") {
        filter.kind = Kind::Keepers;
        const qsizetype bar = value.lastIndexOf(u'|');
        filter.name = bar < 0 ? value : value.left(bar);
        filter.camera = bar < 0 ? QString() : value.mid(bar + 1);
    } else {
        return std::nullopt;
    }
    if (!ok)
        return std::nullopt;
    return filter;
}

QString InsightsFilter::toString() const
{
    switch (kind) {
    case Kind::Camera:
        return u"camera:"_s + name;
    case Kind::Lens:
        return u"lens:"_s + name;
    case Kind::FocalLength:
        return u"focal:"_s + QString::number(stop, 'g', 10);
    case Kind::Aperture:
        return u"aperture:"_s + QString::number(stop, 'g', 10);
    case Kind::Iso:
        return u"iso:"_s + QString::number(stop, 'g', 10);
    case Kind::Shutter:
        return u"shutter:"_s + QString::number(stop, 'g', 10);
    case Kind::Hour:
        return u"hour:"_s + QString::number(hour);
    case Kind::Keepers:
        return u"keepers:"_s + name + u'|' + camera;
    }
    return {};
}

// MARK: - Summary

namespace PhotoInsights {

bool isKeeper(const CullMark &mark)
{
    return mark.flag == CullFlag::Pick || (mark.flag != CullFlag::Reject && mark.rating >= 3);
}

InsightsSummary summarize(const std::vector<InsightsRow> &rows)
{
    InsightsSummary summary;
    QHash<QString, int> cameras, lenses;
    std::map<double, int> focal, aperture, iso, shutter;
    // Key: lens, or "\n" + camera for photos without a lens name.
    QHash<QString, std::pair<int, int>> rates;
    QHash<QString, std::pair<QString, QString>> rateNames;
    for (const auto &row : rows) {
        ++summary.analysed;
        const auto &facts = row.facts;
        const bool keeper = isKeeper(row.mark);
        if (!row.mark.isEmpty())
            ++summary.reviewed;
        if (keeper)
            ++summary.keepers;
        if (facts.hasCameraData())
            ++summary.withCameraData;
        if (facts.camera)
            ++cameras[*facts.camera];
        if (facts.lens)
            ++lenses[*facts.lens];
        if (const auto v = facts.chartFocalLength())
            ++focal[StopScale::focalLength().stop(*v)];
        if (facts.aperture)
            ++aperture[StopScale::aperture().stop(*facts.aperture)];
        if (facts.iso)
            ++iso[StopScale::iso().stop(*facts.iso)];
        if (facts.exposure)
            ++shutter[StopScale::shutter().stop(*facts.exposure)];
        if (facts.hour && *facts.hour >= 0 && *facts.hour < 24)
            ++summary.hours[size_t(*facts.hour)];
        if (facts.lens || facts.camera) {
            const QString key = facts.lens ? *facts.lens : u'\n' + *facts.camera;
            auto &value = rates[key];
            ++value.first;
            if (keeper)
                ++value.second;
            rateNames.insert(key, {facts.lens.value_or(QString()), facts.lens ? QString() : facts.camera.value_or(QString())});
        }
    }
    auto byCount = [](const QHash<QString, int> &counts) {
        std::vector<InsightsBar> bars;
        for (auto it = counts.cbegin(); it != counts.cend(); ++it)
            bars.push_back({it.key(), 0, it.value()});
        std::sort(bars.begin(), bars.end(), [&](const InsightsBar &a, const InsightsBar &b) {
            return a.count != b.count ? a.count > b.count : QString::compare(a.key, b.key, Qt::CaseInsensitive) < 0;
        });
        return bars;
    };
    auto byStop = [](const std::map<double, int> &counts) {
        std::vector<InsightsBar> bars;
        for (const auto &[stop, count] : counts)
            bars.push_back({QString(), stop, count});
        return bars;
    };
    summary.cameras = byCount(cameras);
    summary.lenses = byCount(lenses);
    summary.focalLengths = byStop(focal);
    summary.apertures = byStop(aperture);
    summary.isos = byStop(iso);
    summary.shutterSpeeds = byStop(shutter);
    // Only where something was reviewed at all: a rate of 0 % for a library nobody culled says nothing.
    if (summary.reviewed > 0) {
        for (auto it = rates.cbegin(); it != rates.cend(); ++it) {
            if (it.value().first < minimumForRate)
                continue;
            const auto names = rateNames.value(it.key());
            summary.keeperRates.push_back({names.first, names.second, it.value().first, it.value().second});
        }
        std::sort(summary.keeperRates.begin(), summary.keeperRates.end(), [](const KeeperRate &a, const KeeperRate &b) {
            if (a.rate() != b.rate())
                return a.rate() > b.rate();
            if (a.total != b.total)
                return a.total > b.total;
            return (a.lens + u'|' + a.camera) < (b.lens + u'|' + b.camera);
        });
    }
    return summary;
}

QString focalText(double stop)
{
    return formatNumber(stop) + u" mm"_s;
}

QString apertureText(double stop)
{
    return u"ƒ/"_s + formatNumber(stop);
}

QString isoText(double stop)
{
    return u"ISO "_s + QString::number(qint64(std::llround(stop)));
}

QString shutterText(double seconds)
{
    if (seconds <= 0)
        return {};
    if (seconds < 0.4)
        return u"1/"_s + QString::number(qint64(std::llround(1.0 / seconds))) + u" s"_s;
    return formatNumber(std::round(seconds * 10) / 10) + u" s"_s;
}

QString exposureLine(const ExifFacts &facts)
{
    QStringList parts;
    if (const auto focal = facts.chartFocalLength())
        parts << formatNumber(std::round(*focal)) + u" mm"_s;
    if (facts.aperture)
        parts << u"ƒ/"_s + formatNumber(std::round(*facts.aperture * 10) / 10);
    if (facts.exposure)
        parts << shutterText(*facts.exposure);
    if (facts.iso)
        parts << u"ISO "_s + QString::number(*facts.iso);
    return parts.join(u' ');
}

} // namespace PhotoInsights

} // namespace ncp::domain
