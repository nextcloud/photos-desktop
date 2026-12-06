// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosBackup/BackupNaming.swift.

#include "BackupNaming.h"
#include "BackupMatcher.h"

#include <QCoreApplication>
#include <QLocale>
#include <QRegularExpression>

#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::backup {

QString toString(Subfolders subfolders)
{
    switch (subfolders) {
    case Subfolders::None: return u"none"_s;
    case Subfolders::Year: return u"year"_s;
    case Subfolders::YearMonth: return u"yearMonth"_s;
    case Subfolders::YearMonthDay: return u"yearMonthDay"_s;
    }
    return u"yearMonth"_s;
}

Subfolders subfoldersFromString(const QString &text)
{
    if (text == u"none")
        return Subfolders::None;
    if (text == u"year")
        return Subfolders::Year;
    if (text == u"yearMonthDay")
        return Subfolders::YearMonthDay;
    return Subfolders::YearMonth;
}

namespace BackupNaming {

QString folder(const QString &base, Subfolders subfolders, double captureTime, const QTimeZone &zone)
{
    const QDate date = QDateTime::fromSecsSinceEpoch(qint64(std::floor(captureTime)), zone).date();
    const QString year = u"%1"_s.arg(date.year(), 4, 10, QLatin1Char('0'));
    const QString month = u"%1"_s.arg(date.month(), 2, 10, QLatin1Char('0'));
    const QString day = u"%1"_s.arg(date.day(), 2, 10, QLatin1Char('0'));
    const QString trimmed = base.endsWith(u'/') ? base.chopped(1) : base;
    switch (subfolders) {
    case Subfolders::None: return trimmed.isEmpty() ? u"/"_s : trimmed;
    case Subfolders::Year: return trimmed + u'/' + year;
    case Subfolders::YearMonth: return trimmed + u'/' + year + u'/' + month;
    case Subfolders::YearMonthDay: return trimmed + u'/' + year + u'/' + month + u'/' + day;
    }
    return trimmed;
}

std::optional<QString> number(const QString &originalName)
{
    static const QRegularExpression digits(u"\\d+"_s);
    const auto m = digits.match(BackupMatcher::baseName(originalName));
    if (!m.hasMatch())
        return std::nullopt;
    return m.captured();
}

bool isAppleEditedName(const QString &originalName)
{
    static const QRegularExpression edited(u"^[A-Za-z]{3}_E\\d+$"_s);
    return edited.match(BackupMatcher::baseName(originalName)).hasMatch();
}

QString applyMask(const QString &mask, const QDateTime &date)
{
    const QLocale posix = QLocale::c();
    static const QList<std::pair<QString, QString>> tokens{
        {u"YYYY"_s, u"yyyy"_s}, {u"MMM"_s, u"MMM"_s}, {u"ampm"_s, u"AP"_s}, {u"YY"_s, u"yy"_s}, {u"MM"_s, u"MM"_s},
        {u"DD"_s, u"dd"_s},     {u"HH"_s, u"HH"_s},   {u"hh"_s, u"hh"_s},   {u"mm"_s, u"mm"_s}, {u"ss"_s, u"ss"_s}};
    QString result;
    qsizetype i = 0;
    while (i < mask.size()) {
        bool matched = false;
        for (const auto &[token, pattern] : tokens) {
            if (QStringView(mask).mid(i).startsWith(token)) {
                if (token == u"hh") {
                    // 12-hour clock: Qt's `hh` follows the presence of AP in the same format, so compute it directly.
                    const int hour = date.time().hour() % 12;
                    result += u"%1"_s.arg(hour == 0 ? 12 : hour, 2, 10, QLatin1Char('0'));
                } else {
                    result += posix.toString(date, pattern);
                }
                i += token.size();
                matched = true;
                break;
            }
        }
        if (!matched)
            result += mask.at(i++);
    }
    return result;
}

int stableCounter(const QString &sha256)
{
    bool ok = false;
    const quint32 head = sha256.left(8).toUInt(&ok, 16);
    return ok ? int(head % 10'000) : 0;
}

QString fileName(const QString &originalName, const QString &fileExtension, bool isVideo, double captureTime,
                 const Naming &naming, int counter, const QTimeZone &zone)
{
    const QString ext = fileExtension.toLower();
    if (naming.style == Naming::Style::Original)
        return BackupMatcher::baseName(originalName) + u'.' + ext;
    const QDateTime date = QDateTime::fromSecsSinceEpoch(qint64(std::floor(captureTime)), zone);
    const QString digits = number(originalName).value_or(u"%1"_s.arg(counter % 10'000, 4, 10, QLatin1Char('0')));
    QString name;
    if (!naming.mask.isEmpty())
        name = applyMask(naming.mask, date) + u' ' + digits;
    else
        name = QLocale::c().toString(date, u"yy-MM-dd HH-mm-ss"_s) + u' ' + digits;
    // The Files-app scheme drops the `E` of `IMG_E1234`; without a marker the edit would get the original's name.
    if (isAppleEditedName(originalName) || originalName.contains(editedSuffix, Qt::CaseInsensitive))
        name += editedSuffix;
    if (naming.typePrefix)
        name = (isVideo ? QCoreApplication::translate("BackupNaming", "Video") : QCoreApplication::translate("BackupNaming", "Photo")) +
               u' ' + name;
    return name + u'.' + ext;
}

QString conflictName(const QString &name, int n)
{
    const QString base = BackupMatcher::baseName(name);
    const QString ext = BackupMatcher::extension(name);
    return base + u" (%1)"_s.arg(n) + (ext.isEmpty() ? QString() : u'.' + ext);
}

} // namespace BackupNaming

} // namespace ncp::backup
