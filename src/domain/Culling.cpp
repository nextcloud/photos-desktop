// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosModel/Culling.swift, PhotosDomain/LoupeAnalysis.swift (LoupeGeometry.advanced,
// window).

#include "Culling.h"

#include <QHashFunctions>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain {

CullMark::CullMark(int stars, CullFlag f)
    : rating(std::clamp(stars, 0, CullTags::maxRating))
    , flag(f)
{
}

namespace CullTags {

size_t qHash(const Meaning &meaning, size_t seed)
{
    return ::qHashMulti(seed, int(meaning.kind), meaning.stars, int(meaning.flag));
}

QString ratingName(int stars)
{
    return QString(std::clamp(stars, 1, maxRating), QChar(star));
}

QStringList ratingNames()
{
    QStringList names;
    for (int stars = 1; stars <= maxRating; ++stars)
        names << ratingName(stars);
    return names;
}

QStringList allNames()
{
    return ratingNames() << pick << rejected;
}

std::optional<Meaning> meaning(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (!trimmed.isEmpty() && trimmed.size() <= maxRating
        && std::all_of(trimmed.cbegin(), trimmed.cend(), [](QChar c) { return c == QChar(star); }))
        return Meaning::rating(int(trimmed.size()));
    if (trimmed.compare(pick, Qt::CaseInsensitive) == 0)
        return Meaning::ofFlag(CullFlag::Pick);
    if (trimmed.compare(rejected, Qt::CaseInsensitive) == 0)
        return Meaning::ofFlag(CullFlag::Reject);
    return std::nullopt;
}

std::optional<QString> name(const Meaning &meaning)
{
    if (meaning.kind == Meaning::Kind::Rating)
        return meaning.stars > 0 ? std::optional<QString>(ratingName(meaning.stars)) : std::nullopt;
    switch (meaning.flag) {
    case CullFlag::Pick:
        return pick;
    case CullFlag::Reject:
        return rejected;
    case CullFlag::None:
        break;
    }
    return std::nullopt;
}

CullMark mark(const QStringList &tagNames)
{
    int rating = 0;
    bool picked = false;
    bool isRejected = false;
    for (const auto &tag : tagNames) {
        const auto m = meaning(tag);
        if (!m)
            continue;
        if (m->kind == Meaning::Kind::Rating)
            rating = std::max(rating, m->stars);
        else if (m->flag == CullFlag::Pick)
            picked = true;
        else if (m->flag == CullFlag::Reject)
            isRejected = true;
    }
    return CullMark(rating, picked ? CullFlag::Pick : (isRejected ? CullFlag::Reject : CullFlag::None));
}

QSet<Meaning> meanings(const CullMark &mark)
{
    QSet<Meaning> result;
    if (mark.rating > 0)
        result.insert(Meaning::rating(mark.rating));
    if (mark.flag != CullFlag::None)
        result.insert(Meaning::ofFlag(mark.flag));
    return result;
}

Changes changes(const QStringList &current, const CullMark &target)
{
    const auto wanted = meanings(target);
    Changes result;
    QSet<Meaning> present;
    for (const auto &tag : current) {
        const auto m = meaning(tag);
        if (!m)
            continue;
        if (wanted.contains(*m) && !present.contains(*m))
            present.insert(*m);
        else
            result.remove.insert(tag);
    }
    result.add = wanted - present;
    return result;
}

} // namespace CullTags

std::optional<CullCommand> CullCommand::fromKey(QChar key)
{
    switch (key.toLower().unicode()) {
    case u'p':
        return ofFlag(CullFlag::Pick);
    case u'x':
        return ofFlag(CullFlag::Reject);
    case u'u':
        return ofFlag(CullFlag::None);
    default:
        break;
    }
    if (key >= u'0' && key <= u'5')
        return rate(key.unicode() - u'0');
    return std::nullopt;
}

CullMark CullCommand::applied(const CullMark &mark) const
{
    CullMark result = mark;
    if (kind == Kind::Rate)
        result.rating = std::clamp(stars, 0, CullTags::maxRating);
    else
        result.flag = flag;
    return result;
}

bool CullFilter::matches(const CullMark &mark) const
{
    switch (kind) {
    case Kind::All:
        return true;
    case Kind::Picks:
        return mark.flag == CullFlag::Pick;
    case Kind::Rejected:
        return mark.flag == CullFlag::Reject;
    case Kind::Unflagged:
        return mark.flag == CullFlag::None;
    case Kind::NotRejected:
        return mark.flag != CullFlag::Reject;
    case Kind::Rating:
        return mark.rating >= stars;
    case Kind::Unrated:
        return mark.rating == 0;
    }
    return true;
}

CullFilter CullFilter::fromString(const QString &text)
{
    if (text == u"picks")
        return {Kind::Picks, 0};
    if (text == u"rejected")
        return {Kind::Rejected, 0};
    if (text == u"unflagged")
        return {Kind::Unflagged, 0};
    if (text == u"notRejected")
        return {Kind::NotRejected, 0};
    if (text == u"unrated")
        return {Kind::Unrated, 0};
    if (text.startsWith(u"rating:")) {
        bool ok = false;
        const int stars = text.mid(7).toInt(&ok);
        if (ok && stars >= 1)
            return {Kind::Rating, std::min(stars, CullTags::maxRating)};
    }
    return {};
}

QString CullFilter::toString() const
{
    switch (kind) {
    case Kind::All:
        return u"all"_s;
    case Kind::Picks:
        return u"picks"_s;
    case Kind::Rejected:
        return u"rejected"_s;
    case Kind::Unflagged:
        return u"unflagged"_s;
    case Kind::NotRejected:
        return u"notRejected"_s;
    case Kind::Rating:
        return u"rating:"_s + QString::number(stars);
    case Kind::Unrated:
        return u"unrated"_s;
    }
    return u"all"_s;
}

int cullAdvanced(int index, int count)
{
    if (count <= 0)
        return 0;
    return std::min(index + 1, count - 1);
}

std::pair<int, int> cullWindow(int index, int count, int radius)
{
    if (count <= 0)
        return {0, 0};
    const int lower = std::max(0, std::min(index, count - 1) - radius);
    const int upper = std::min(count, std::max(index, 0) + radius + 1);
    return {lower, std::max(lower, upper)};
}

} // namespace ncp::domain
