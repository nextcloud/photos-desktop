// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/FuzzyMatch.swift.

#include "FuzzyMatch.h"

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace ncp::domain::FuzzyMatch {

QString fold(const QString &text)
{
    const QString decomposed = text.normalized(QString::NormalizationForm_KD);
    QString result;
    result.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        const auto category = c.category();
        if (category == QChar::Mark_NonSpacing || category == QChar::Mark_SpacingCombining || category == QChar::Mark_Enclosing)
            continue;
        result.append(c);
    }
    return result.toCaseFolded().toLower();
}

QStringList words(const QString &text)
{
    const QString folded = fold(text);
    QStringList result;
    QString current;
    for (const QChar c : folded) {
        if (c.isLetterOrNumber()) {
            current.append(c);
        } else if (!current.isEmpty()) {
            result.append(current);
            current.clear();
        }
    }
    if (!current.isEmpty())
        result.append(current);
    return result;
}

std::optional<double> score(const QString &query, const QString &name, const QStringList &keywords)
{
    return scoreWords(words(query), name, keywords);
}

std::optional<double> scoreWords(const QStringList &typed, const QString &name, const QStringList &keywords)
{
    if (typed.isEmpty())
        return std::nullopt;
    const QStringList nameWords = words(name);
    QStringList keywordWords;
    for (const auto &keyword : keywords)
        keywordWords += words(keyword);
    const QString joined = nameWords.join(QString());
    constexpr int unknown = std::numeric_limits<int>::max();
    double total = 0;
    QList<int> positions;
    for (const auto &word : typed) {
        double best = 0;
        int position = unknown;
        for (int index = 0; index < nameWords.size(); ++index) {
            const double value = wordScore(word, nameWords[index]);
            if (value > best) {
                best = value;
                position = index;
            }
        }
        // The start of the whole name, across its words: "newal" for "New album".
        if (best < 0.75 && nameWords.size() > 1 && joined.startsWith(word) && word.size() >= 3) {
            best = 0.75;
            position = 0;
        }
        for (const auto &candidate : keywordWords)
            best = std::max(best, wordScore(word, candidate) * 0.75);
        if (best <= 0)
            return std::nullopt;
        total += best;
        positions.append(position);
    }
    double result = total / double(typed.size());
    // Words typed in the name's order rank above the same words in another order.
    QList<int> known;
    for (int p : positions) {
        if (p != unknown)
            known.append(p);
    }
    if (known.size() > 1 && std::is_sorted(known.begin(), known.end()))
        result += 0.05;
    // A name the query covers completely ("lisbon" for "Lisbon") ranks above a longer one ("Lisbon airport").
    if (typed.size() == nameWords.size() && typed == nameWords)
        result += 0.05;
    // Of two names that match alike, the one with fewer other words first ("Lisbon" before "Lisbon 2025").
    result -= 0.01 * double(std::min<qsizetype>(std::max<qsizetype>(nameWords.size() - typed.size(), 0), 4));
    return result;
}

double wordScore(const QString &typed, const QString &word)
{
    if (typed == word)
        return 1;
    if (word.startsWith(typed))
        return 0.9;
    if (typed.size() >= 2 && word.contains(typed))
        return 0.6;
    if (typed.size() >= 4 && isOneEditApart(typed, word))
        return 0.45;
    if (typed.size() >= 3) {
        if (const auto spread = subsequenceSpread(typed, word))
            return 0.3 * double(typed.size()) / double(*spread);
    }
    return 0;
}

bool isOneEditApart(const QString &a, const QString &b)
{
    const qsizetype xn = a.size();
    const qsizetype yn = b.size();
    if (std::abs(xn - yn) > 1) {
        // A longer word: compare with its start of the same length (and one more), as a prefix.
        if (yn <= xn)
            return false;
        return isOneEditApart(a, b.left(xn)) || isOneEditApart(a, b.left(xn + 1));
    }
    qsizetype i = 0, j = 0;
    int edits = 0;
    while (i < xn && j < yn) {
        if (a[i] == b[j]) {
            ++i;
            ++j;
            continue;
        }
        if (++edits > 1)
            return false;
        if (xn > yn) {
            ++i;
        } else if (xn < yn) {
            ++j;
        } else if (i + 1 < xn && j + 1 < yn && a[i] == b[j + 1] && a[i + 1] == b[j]) {
            // Two neighbours swapped.
            i += 2;
            j += 2;
        } else {
            ++i;
            ++j;
        }
    }
    edits += int((xn - i) + (yn - j));
    return edits <= 1;
}

std::optional<int> subsequenceSpread(const QString &typed, const QString &word)
{
    if (typed.isEmpty() || word.isEmpty() || word.front() != typed.front())
        return std::nullopt;
    qsizetype index = 0;
    qsizetype last = 0;
    for (const QChar c : typed) {
        while (index < word.size() && word[index] != c)
            ++index;
        if (index >= word.size())
            return std::nullopt;
        last = index;
        ++index;
    }
    return int(last + 1);
}

} // namespace ncp::domain::FuzzyMatch
