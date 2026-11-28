// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BatchRename.h"

#include <QDateTime>
#include <QTimeZone>

#include <algorithm>
#include <numeric>

using namespace Qt::StringLiterals;

namespace ncp::domain::BatchRename {

QStringList tokens()
{
    return {u"{date}"_s, u"{time}"_s, u"{name}"_s, u"{place}"_s, u"{country}"_s, u"{counter}"_s,
            u"{year}"_s, u"{month}"_s, u"{day}"_s};
}

QString baseName(const QString &name)
{
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot > 0 ? name.left(dot) : name;
}

QString extension(const QString &name)
{
    const qsizetype dot = name.lastIndexOf(u'.');
    return dot > 0 ? name.mid(dot + 1) : QString();
}

static QString join(const QString &base, const QString &ext)
{
    return ext.isEmpty() ? base : base + u'.' + ext;
}

QString sanitized(const QString &name, const QString &fallback)
{
    static const QString forbidden = u"/\\:*?\"<>|\n\r\t"_s;
    QString cleaned;
    cleaned.reserve(name.size());
    for (const QChar c : name)
        cleaned.append(forbidden.contains(c) ? u'-' : c);
    while (cleaned.contains(u"  "_s))
        cleaned.replace(u"  "_s, u" "_s);
    static const QString trim = u" .-_"_s;
    qsizetype from = 0, to = cleaned.size();
    while (from < to && trim.contains(cleaned[from]))
        ++from;
    while (to > from && trim.contains(cleaned[to - 1]))
        --to;
    cleaned = cleaned.mid(from, to - from);
    return cleaned.isEmpty() ? fallback : cleaned.left(200);
}

QString render(const QString &pattern, const File &file, int counter)
{
    // The recorded wall-clock time: the capture time in the photo's own offset, else UTC.
    const QDateTime time = QDateTime::fromMSecsSinceEpoch(qint64(file.time * 1000), QTimeZone::fromSecondsAheadOfUtc(file.offset.value_or(0)));
    auto two = [](int value) { return QString::number(value).rightJustified(2, u'0'); };
    const QDate d = time.date();
    const QTime t = time.time();
    const QString year = QString::number(d.year()).rightJustified(4, u'0');
    const QHash<QString, QString> values{
        {u"name"_s, baseName(file.name)},
        {u"year"_s, year},
        {u"month"_s, two(d.month())},
        {u"day"_s, two(d.day())},
        {u"hour"_s, two(t.hour())},
        {u"minute"_s, two(t.minute())},
        {u"second"_s, two(t.second())},
        {u"date"_s, year + u'-' + two(d.month()) + u'-' + two(d.day())},
        {u"time"_s, two(t.hour()) + u'-' + two(t.minute()) + u'-' + two(t.second())},
        {u"place"_s, file.place},
        {u"country"_s, file.country},
        {u"counter"_s, QString::number(counter).rightJustified(3, u'0')},
    };
    QString output;
    qsizetype i = 0;
    while (i < pattern.size()) {
        const qsizetype open = pattern.indexOf(u'{', i);
        if (open < 0) {
            output += pattern.mid(i);
            break;
        }
        output += pattern.mid(i, open - i);
        const qsizetype close = pattern.indexOf(u'}', open);
        if (close < 0) {
            output += pattern.mid(open);
            break;
        }
        const QString token = pattern.mid(open + 1, close - open - 1);
        bool ok = false;
        const int digits = token.startsWith(u"counter:"_s) ? token.mid(8).toInt(&ok) : 0;
        if (ok && digits >= 1 && digits <= 9)
            output += QString::number(counter).rightJustified(digits, u'0');
        else if (const auto it = values.constFind(token.toLower()); it != values.constEnd())
            output += *it;
        else
            output += pattern.mid(open, close - open + 1);
        i = close + 1;
    }
    return sanitized(output, baseName(file.name));
}

QHash<FileId, QString> names(const QString &pattern, const QList<File> &files, int start, const QHash<QString, QSet<QString>> &existing)
{
    // The counter follows the capture time (oldest first; the selection's order among equals).
    QList<qsizetype> order(files.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](qsizetype a, qsizetype b) { return files[a].time < files[b].time; });
    QHash<FileId, int> counters;
    for (qsizetype position = 0; position < order.size(); ++position)
        counters.insert(files[order[position]].fileId, start + int(position));

    QHash<QString, QSet<QString>> taken;
    for (auto it = existing.begin(); it != existing.end(); ++it) {
        QSet<QString> lower;
        for (const auto &name : it.value())
            lower.insert(name.toLower());
        taken.insert(it.key(), lower);
    }
    // A file keeps its own name free: renaming a file to the name it has is no collision.
    for (const auto &file : files)
        taken[file.folder].remove(file.name.toLower());

    QHash<FileId, QString> result;
    for (const auto &file : files) {
        const QString base = render(pattern, file, counters.value(file.fileId, start));
        const QString ext = extension(file.name);
        QString candidate = join(base, ext);
        int suffix = 2;
        auto &folder = taken[file.folder];
        while (folder.contains(candidate.toLower()))
            candidate = join(base + u" ("_s + QString::number(suffix++) + u')', ext);
        folder.insert(candidate.toLower());
        result.insert(file.fileId, candidate);
    }
    return result;
}

} // namespace ncp::domain::BatchRename
