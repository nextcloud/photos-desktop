// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotoOfDayModel.h"

#include "AmbientQueries.h"
#include "PreviewUrl.h"
#include "store/Sqlite.h"

#include <QDateTime>
#include <QLocale>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcPhotoOfDay, "ncp.photoofday")

namespace ncp::ui {

PhotoOfDayModel::PhotoOfDayModel(QObject *parent)
    : QObject(parent)
{
    // A new day: a new photo (checked every 10 minutes, as the memories are).
    m_dayTimer.setInterval(10 * 60 * 1000);
    connect(&m_dayTimer, &QTimer::timeout, this, [this] {
        if (QDate::currentDate() != m_day)
            reload();
    });
    m_dayTimer.start();
    // The first sync fills the index: choose again once, when the photo is still missing.
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &PhotoOfDayModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this, [this](const QString &path, const QSet<QString> &tables) {
        if (m_session && path == m_session->databasePath() && tables.contains(u"media"_s) && m_fileId == 0)
            m_debounce.start(3000);
    });
}

void PhotoOfDayModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

QString PhotoOfDayModel::source() const
{
    if (m_fileId <= 0)
        return {};
    return previewUrl(m_fileId, m_etag, 1024, m_mimeType);
}

void PhotoOfDayModel::reload()
{
    m_day = QDate::currentDate();
    if (!m_session) {
        m_fileId = 0;
        Q_EMIT changed();
        return;
    }
    const QString path = m_session->databasePath();
    const QString accountId = m_session->accountId();
    const double now = double(QDateTime::currentSecsSinceEpoch());
    const qint64 today = domain::PhotoOfDay::dayNumber(now);
    const auto recent = AmbientQueries::recentlyShown(accountId, today);
    const auto generation = ++m_generation;
    QtConcurrent::run([path, now, recent]() -> std::optional<AmbientQueries::DailyPhoto> {
        try {
            return AmbientQueries::photoOfDay(AmbientQueries::reader(path), now, recent);
        } catch (const store::SqlError &error) {
            qCWarning(lcPhotoOfDay) << "photo of the day:" << error.message();
            return std::nullopt;
        }
    }).then(this, [this, generation, accountId, today](std::optional<AmbientQueries::DailyPhoto> pick) {
        if (generation != m_generation)
            return;
        if (!pick) {
            m_fileId = 0;
            m_caption.clear();
        } else {
            m_fileId = pick->photo.fileId;
            m_etag = pick->photo.etag;
            m_mimeType = pick->photo.mimeType;
            m_caption = AmbientQueries::caption(pick->choice);
            m_dateText = QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(pick->choice.takenAt)).date(), QLocale::LongFormat);
            AmbientQueries::remember(accountId, today, m_fileId);
        }
        Q_EMIT changed();
    });
}

} // namespace ncp::ui
