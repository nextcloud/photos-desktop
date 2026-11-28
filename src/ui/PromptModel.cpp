// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosCore/SessionModel+Family.swift (weekly prompts) and
// PhotosStore/Queries/FamilyStore.swift (`photosTaken(in:)`).

#include "PromptModel.h"

#include "domain/DateText.h"
#include "platform/DesktopNotifier.h"
#include "store/FamilyStore.h"

#include <QCryptographicHash>
#include <QSettings>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
QString dates(const domain::WeeklyPrompt &prompt)
{
    return domain::DateRangeLabel::forRange(prompt.weekStart, prompt.weekEnd);
}
} // namespace

PromptModel::PromptModel(QObject *parent)
    : QObject(parent)
{
    // Checked every 15 minutes while the app runs.
    m_reminderTimer.setInterval(15 * 60 * 1000);
    connect(&m_reminderTimer, &QTimer::timeout, this, [this] { remindIfDue(); });
}

PromptModel::~PromptModel() = default;

QString PromptModel::key(const QString &name) const
{
    const QString account = m_session ? m_session->accountId() : QString();
    return u"prompts/"_s + QString::fromLatin1(QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha1).toHex().left(12)) +
           u'/' + name;
}

void PromptModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    m_session = session;
    if (m_session) {
        // Albums change when the photos were added (here or in the Apple app): counts again.
        connect(m_session, &core::Session::syncChanged, this, [this] {
            if (m_session && !m_session->syncing())
                reload();
        });
    }
    Q_EMIT sessionChanged();
    reload();
    // linux-pass: QML may set remindersHere before the session (and the session comes after the sign-in): a due
    // reminder waited for the first 15-minute check.
    if (m_remindersHere)
        remindIfDue();
}

bool PromptModel::enabled() const
{
    return m_session && QSettings().value(key(u"enabled"_s), false).toBool();
}

void PromptModel::setEnabled(bool value)
{
    if (!m_session || value == enabled())
        return;
    QSettings settings;
    settings.setValue(key(u"enabled"_s), value);
    if (value && !settings.contains(key(u"since"_s)))
        settings.setValue(key(u"since"_s), QDateTime::currentDateTime());
    reload();
}

bool PromptModel::remindersEnabled() const
{
    return m_session && QSettings().value(key(u"reminders"_s), false).toBool();
}

void PromptModel::setRemindersEnabled(bool value)
{
    if (!m_session)
        return;
    QSettings().setValue(key(u"reminders"_s), value);
    reload();
}

void PromptModel::setRemindersHere(bool value)
{
    if (value == m_remindersHere)
        return;
    m_remindersHere = value;
    if (value && !m_notifier) {
        m_notifier = new platform::DesktopNotifier(this);
        connect(m_notifier, &platform::DesktopNotifier::activated, this, [this](const QString &activated) {
            if (activated == u"prompt")
                Q_EMIT openRequested();
        });
    }
    if (value)
        m_reminderTimer.start();
    else
        m_reminderTimer.stop();
    Q_EMIT changed();
    remindIfDue();
}

QString PromptModel::albumIdNamed(const QString &name) const
{
    if (!m_session)
        return {};
    for (const auto &album : m_session->store().albums(AlbumKind::Own)) {
        if (album.title == name || album.name == name)
            return album.id();
    }
    return {};
}

int PromptModel::albumCount(const QString &albumId) const
{
    if (!m_session || albumId.isEmpty())
        return 0;
    const auto album = m_session->store().album(albumId);
    return album ? album->itemCount : 0;
}

void PromptModel::reload()
{
    m_current.clear();
    m_history.clear();
    m_weekItems.clear();
    m_addedIds.clear();
    m_weekCount = 0;
    if (!m_session) {
        Q_EMIT changed();
        return;
    }
    const QDateTime now = QDateTime::currentDateTime();
    const auto prompt = domain::PromptWeeks::prompt(now);
    const QString albumId = albumIdNamed(prompt.albumName());
    m_current = {{u"index"_s, prompt.index},
                 {u"id"_s, prompt.theme.id},
                 {u"title"_s, prompt.theme.title},
                 {u"hint"_s, prompt.theme.hint},
                 {u"dates"_s, dates(prompt)},
                 {u"albumName"_s, prompt.albumName()},
                 {u"albumId"_s, albumId},
                 {u"added"_s, albumCount(albumId)},
                 {u"reminder"_s, domain::PromptWeeks::reminderDate(prompt)}};
    if (enabled()) {
        // The user's own photos of the week, and which are in the album already.
        store::FamilyStore family(m_session->store());
        QStringList ids;
        QSet<qint64> week;
        for (const auto &item : family.photosTaken(prompt.weekStart, prompt.weekEnd, {})) {
            ids.append(QString::number(item.fileId));
            week.insert(item.fileId);
        }
        m_weekItems = ids.join(u',');
        m_weekCount = int(ids.size());
        if (!albumId.isEmpty()) {
            auto statement = m_session->store().db().prepare(u"SELECT fileId FROM albumItem WHERE albumId = ?"_s);
            statement.bind(1, albumId);
            while (statement.step()) {
                if (week.contains(statement.int64(0)))
                    m_addedIds.append(statement.int64(0));
            }
        }
        const QDateTime since = QSettings().value(key(u"since"_s), now).toDateTime();
        for (const auto &past : domain::PromptWeeks::history(since, now)) {
            const QString pastAlbum = albumIdNamed(past.albumName());
            m_history.append(QVariantMap{{u"index"_s, past.index},
                                         {u"title"_s, past.theme.title},
                                         {u"hint"_s, past.theme.hint},
                                         {u"dates"_s, dates(past)},
                                         {u"albumName"_s, past.albumName()},
                                         {u"albumId"_s, pastAlbum},
                                         {u"added"_s, albumCount(pastAlbum)}});
        }
    }
    Q_EMIT changed();
}

void PromptModel::addPhotos(const QVariantList &fileIds)
{
    if (!m_session || fileIds.isEmpty())
        return;
    const QString name = m_current.value(u"albumName"_s).toString();
    QString albumId = albumIdNamed(name);
    if (albumId.isEmpty())
        albumId = m_session->createAlbum(name); // the outbox sends the adds after the album is made (ordered per album)
    QVariantList fresh;
    for (const auto &id : fileIds) {
        if (!m_addedIds.contains(id.toLongLong()))
            fresh.append(id.toLongLong());
    }
    if (fresh.isEmpty())
        return;
    m_session->addToAlbum(albumId, fresh);
    // Done for this week: no reminder.
    QSettings().setValue(key(u"lastNotified"_s), m_current.value(u"index"_s).toInt());
    reload();
    Q_EMIT added(int(fresh.size()), name);
}

bool PromptModel::remindIfDue(bool force)
{
    if (!m_session || !enabled() || (!remindersEnabled() && !force) || (!m_remindersHere && !force))
        return false;
    const QDateTime now = QDateTime::currentDateTime();
    const auto prompt = domain::PromptWeeks::prompt(now);
    QSettings settings;
    const bool due = now >= domain::PromptWeeks::reminderDate(prompt) && now < prompt.weekEnd;
    const bool done = albumCount(albumIdNamed(prompt.albumName())) > 0 || settings.value(key(u"lastNotified"_s), -999999).toInt() == prompt.index;
    if (!force && (!due || done))
        return false;
    if (!m_notifier) {
        m_notifier = new platform::DesktopNotifier(this);
        connect(m_notifier, &platform::DesktopNotifier::activated, this, [this](const QString &activated) {
            if (activated == u"prompt")
                Q_EMIT openRequested();
        });
    }
    // No photo in it, so the app lock needs no special text.
    m_notifier->show(tr("This week: %1").arg(prompt.theme.title), prompt.theme.hint, u"prompt"_s);
    settings.setValue(key(u"lastNotified"_s), prompt.index);
    return true;
}

} // namespace ncp::ui
