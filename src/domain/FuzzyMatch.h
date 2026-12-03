// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Forgiving matching of typed words against names, for the command palette (Apple §16.2, Apple §16.2): "lis" finds
// "Lisbon", "lsbn" and "lisbn" too, "sum 19" finds "Summer 2019". Case and diacritics are ignored.
// Ported from photos-apple: PhotosDomain/FuzzyMatch.swift.

#pragma once

#include <QString>
#include <QStringList>

#include <optional>

namespace ncp::domain::FuzzyMatch {

/// Lower case without diacritics, for comparing.
QString fold(const QString &text);
/// The words of a text: letters and digits, folded. "Women's Day" → ["women", "s", "day"].
QStringList words(const QString &text);
/// The score of `query` for a name with keywords (0…1.1); nothing when it does not match.
///  - 1.0 the whole word, 0.9 the start of a word, 0.75 the start of the name across its words ("newal"),
///  - 0.6 inside a word, 0.45 one typo in a word of at least four letters, 0.3 × density for letters in order.
/// Keywords count three quarters. Bonuses for the name's word order and for typing the whole name.
std::optional<double> score(const QString &query, const QString &name, const QStringList &keywords = {});
/// As `score` for words that are already folded.
std::optional<double> scoreWords(const QStringList &typed, const QString &name, const QStringList &keywords = {});

double wordScore(const QString &typed, const QString &word);
bool isOneEditApart(const QString &a, const QString &b);
std::optional<int> subsequenceSpread(const QString &typed, const QString &word);

} // namespace ncp::domain::FuzzyMatch
