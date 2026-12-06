// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AmbientQueries.h"

#include "store/Readers.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QSettings>

using namespace Qt::StringLiterals;

namespace ncp::ui::AmbientQueries {

store::AccountStore &reader(const QString &databasePath)
{
    return store::threadReader(databasePath);
}

QSet<FileId> recentlyShown(const QString &accountId, qint64 today)
{
    QSettings settings;
    QSet<FileId> result;
    const QStringList entries = settings.value(u"photoOfDay/history/"_s + accountId.toUtf8().toBase64(QByteArray::Base64UrlEncoding)).toStringList();
    for (const auto &entry : entries) {
        const qint64 day = entry.section(u':', 0, 0).toLongLong();
        if (day != today && today - day < domain::PhotoOfDay::repeatWindowDays)
            result.insert(entry.section(u':', 1, 1).toLongLong());
    }
    return result;
}

void remember(const QString &accountId, qint64 today, FileId fileId)
{
    QSettings settings;
    const QString key = u"photoOfDay/history/"_s + accountId.toUtf8().toBase64(QByteArray::Base64UrlEncoding);
    QStringList kept;
    for (const auto &entry : settings.value(key).toStringList()) {
        const qint64 day = entry.section(u':', 0, 0).toLongLong();
        if (day != today && today - day < domain::PhotoOfDay::repeatWindowDays)
            kept << entry;
    }
    kept << QString::number(today) + u':' + QString::number(fileId);
    settings.setValue(key, kept);
}

QString caption(const domain::PhotoOfDayChoice &choice)
{
    QString text;
    switch (choice.reason) {
    case domain::PhotoOfDayChoice::Reason::YearsAgo:
        text = QCoreApplication::translate("PhotoOfDay", "On this day %n year(s) ago", "", choice.years);
        break;
    case domain::PhotoOfDayChoice::Reason::AroundThisDay:
        text = QCoreApplication::translate("PhotoOfDay", "This week %n year(s) ago", "", choice.years);
        break;
    case domain::PhotoOfDayChoice::Reason::Favorite:
        text = QCoreApplication::translate("PhotoOfDay", "From your favourites · %1")
                   .arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(choice.takenAt)).date(), u"MMMM yyyy"_s));
        break;
    }
    if (!choice.place.isEmpty() && choice.reason != domain::PhotoOfDayChoice::Reason::Favorite)
        text += u" · "_s + choice.place;
    return text;
}

} // namespace ncp::ui::AmbientQueries
