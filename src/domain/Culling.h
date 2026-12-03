// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Culling (SPEC-2026-11-27 §7.1 row §15.2; Apple §15.2): ratings 1–5 and the flags Pick / Rejected, kept on the server
// as collaborative system tags with fixed names (`★` … `★★★★★`, `Pick`, `Rejected`) so every device and the web see the
// same. The keys photographers know (P X U 0–5), what a tag means, what has to change on a file, and the grid filters.
// Pure. Ported from photos-apple: PhotosModel/Culling.swift.

#pragma once

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

namespace ncp::domain {

/// Pick, reject or neither.
enum class CullFlag { None, Pick, Reject };

/// The rating and flag of one photo.
struct CullMark
{
    /// 0 (unrated) to 5 stars.
    int rating = 0;
    CullFlag flag = CullFlag::None;

    CullMark() = default;
    CullMark(int stars, CullFlag f = CullFlag::None);
    bool isEmpty() const { return rating == 0 && flag == CullFlag::None; }
    bool operator==(const CullMark &) const = default;
};

namespace CullTags {

inline constexpr int maxRating = 5;
/// "Pick" and "Rejected", as Lightroom calls the two flags.
inline const QString pick = QStringLiteral("Pick");
inline const QString rejected = QStringLiteral("Rejected");
inline constexpr char16_t star = u'★';

/// What a tag stands for: a rating (1–5) or a flag.
struct Meaning
{
    enum class Kind { Rating, Flag };
    Kind kind = Kind::Rating;
    int stars = 0;
    CullFlag flag = CullFlag::None;

    static Meaning rating(int stars) { return {Kind::Rating, stars, CullFlag::None}; }
    static Meaning ofFlag(CullFlag flag) { return {Kind::Flag, 0, flag}; }
    bool operator==(const Meaning &) const = default;
};
size_t qHash(const Meaning &meaning, size_t seed = 0);

/// "★", "★★" … "★★★★★" (clamped to 1–5).
QString ratingName(int stars);
QStringList ratingNames();
/// Every name the app reads and writes.
QStringList allNames();

/// The meaning of a tag, nothing for any other tag. "pick" and "PICK" count as "Pick" (an existing tag of another
/// case that the server reused).
std::optional<Meaning> meaning(const QString &name);
/// The tag name of a meaning (`flag None` has none).
std::optional<QString> name(const Meaning &meaning);

/// The mark that the tags of a file make. Several ratings (two devices at once): the highest counts. Pick and Rejected
/// together: Pick counts, so "Delete Rejected" never deletes a photo someone picked.
CullMark mark(const QStringList &tagNames);
QSet<Meaning> meanings(const CullMark &mark);

struct Changes
{
    /// The names to remove, as the server has them.
    QSet<QString> remove;
    QSet<Meaning> add;
};
/// What has to change on a file whose culling tags are `current` so that it carries `target`. Only what differs; a
/// duplicate of a wanted tag (another case) is removed, one copy stays.
Changes changes(const QStringList &current, const CullMark &target);

} // namespace CullTags

/// A culling key or menu command.
struct CullCommand
{
    enum class Kind { Rate, Flag };
    Kind kind = Kind::Rate;
    /// Rate: 0 clears the rating.
    int stars = 0;
    CullFlag flag = CullFlag::None;

    static CullCommand rate(int stars) { return {Kind::Rate, stars, CullFlag::None}; }
    static CullCommand ofFlag(CullFlag flag) { return {Kind::Flag, 0, flag}; }
    /// P pick, X reject, U unflag, 1–5 stars, 0 none (as Lightroom and Photo Mechanic); nothing for other keys.
    static std::optional<CullCommand> fromKey(QChar key);
    /// The mark after this command; the part it does not touch stays.
    CullMark applied(const CullMark &mark) const;
    bool operator==(const CullCommand &) const = default;
};

/// Which photos a grid shows while culling.
struct CullFilter
{
    enum class Kind { All, Picks, Rejected, Unflagged, NotRejected, Rating, Unrated };
    Kind kind = Kind::All;
    /// Rating: at least this many stars (1–5).
    int stars = 0;

    bool matches(const CullMark &mark) const;
    /// "all", "picks", "rejected", "unflagged", "notRejected", "rating:3", "unrated" (the grid model's property).
    static CullFilter fromString(const QString &text);
    QString toString() const;
    bool operator==(const CullFilter &) const = default;
};

/// The photo after a rating key with auto-advance: the next one, or the same at the end.
int cullAdvanced(int index, int count);
/// The photos a filmstrip keeps loaded around the current one: [lower, upper).
std::pair<int, int> cullWindow(int index, int count, int radius);

} // namespace ncp::domain
