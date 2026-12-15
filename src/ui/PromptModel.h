// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Weekly photo prompts (Apple §16.7.3, Apple §16.7.3): off by default; this week's theme and hint, the user's own
// photos of the week to add, the album "Prompt: <theme>" they go into (the Apple app's album name, so both apps add
// to the same album), the past prompts since the prompts were turned on, and the weekly reminder.
//
// The reminder is a desktop notification (DesktopNotifier) on the week's sixth day from 10:00, not for a week the user
// already added photos to; the app shows it while it runs (in the tray too). It is not scheduled with the system, so a
// closed app shows it at the next start of that week.

#pragma once

#include "core/Session.h"
#include "domain/PromptWeeks.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::platform {
class DesktopNotifier;
}

namespace ncp::ui {

class PromptModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(bool remindersEnabled READ remindersEnabled WRITE setRemindersEnabled NOTIFY changed)
    /// {index, id, title, hint, dates, albumName, albumId, added, reminder}.
    Q_PROPERTY(QVariantMap current READ current NOTIFY changed)
    /// [{index, title, hint, dates, albumName, albumId, added}], newest first.
    Q_PROPERTY(QVariantList history READ history NOTIFY changed)
    /// The user's own photos of this week (comma-separated ids, newest first) and those already in the album.
    Q_PROPERTY(QString weekItems READ weekItems NOTIFY changed)
    Q_PROPERTY(QVariantList addedIds READ addedIds NOTIFY changed)
    Q_PROPERTY(int weekCount READ weekCount NOTIFY changed)
    /// The instance in the main window shows the reminders.
    Q_PROPERTY(bool remindersHere READ remindersHere WRITE setRemindersHere NOTIFY changed)

public:
    explicit PromptModel(QObject *parent = nullptr);
    ~PromptModel() override;

    bool enabled() const;
    void setEnabled(bool value);
    bool remindersEnabled() const;
    void setRemindersEnabled(bool value);
    QVariantMap current() const { return m_current; }
    QVariantList history() const { return m_history; }
    QString weekItems() const { return m_weekItems; }
    QVariantList addedIds() const { return m_addedIds; }
    int weekCount() const { return m_weekCount; }
    bool remindersHere() const { return m_remindersHere; }
    void setRemindersHere(bool value);

    Q_INVOKABLE void reload();
    /// Adds photos to this week's album (made when missing).
    Q_INVOKABLE void addPhotos(const QVariantList &fileIds);
    /// Shows the reminder now when one is due (automation, and after a sync).
    Q_INVOKABLE bool remindIfDue(bool force = false);

Q_SIGNALS:
    void sessionChanged();
    void changed();
    void openRequested();
    void added(int count, const QString &albumName);

private:
    QString key(const QString &name) const;
    QString albumIdNamed(const QString &name) const;
    int albumCount(const QString &albumId) const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QVariantMap m_current;
    QVariantList m_history;
    QString m_weekItems;
    QVariantList m_addedIds;
    int m_weekCount = 0;
    bool m_remindersHere = false;
    QTimer m_reminderTimer;
    platform::DesktopNotifier *m_notifier = nullptr;
};

} // namespace ncp::ui
