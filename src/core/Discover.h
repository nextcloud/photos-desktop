// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Discover services of one account (SPEC-2026-11-27 §7.1 rows §7.9–§7.11): label sync (tags and people), the
// Recognize key, tag and person content, renaming people, assigning tags through the outbox. One per session, created
// on first use as the session's child; work runs on pool threads with the blocking clients. Ported in spirit from
// photos-apple: PhotosCore (people/tags models), PhotosStore/Sync/LabelSync.swift.

#pragma once

#include "Session.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariant>

namespace ncp::core {

class Discover : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int peopleState READ peopleState NOTIFY stateChanged)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY stateChanged)

public:
    /// Whether People can be shown (Apple PE-1).
    enum PeopleState { PeopleUnknown = 0, PeopleReady = 1, PeopleKeyMissing = 2, PeopleFailed = 3 };
    Q_ENUM(PeopleState)

    /// The session's instance (created on first use).
    static Discover *of(Session *session);

    int peopleState() const { return m_peopleState; }
    bool refreshing() const { return m_running > 0; }

    /// Tags and people when due (every 30 minutes, not while the outbox has work), or now with `force`.
    Q_INVOKABLE void refreshLabels(bool force = false);
    /// The full items of a tag (also files outside the timeline folders).
    Q_INVOKABLE void refreshTag(qint64 tagId);
    /// The photos of a person.
    Q_INVOKABLE void refreshPerson(const QString &name);
    Q_INVOKABLE void renamePerson(const QString &name, const QString &newName);
    /// Assignable tags for the picker (into the store, counts untouched).
    Q_INVOKABLE void loadAssignableTags();
    /// Adds and removes tags on files (queued in the outbox).
    Q_INVOKABLE void changeTags(const QVariantList &fileIds, const QVariantList &addTagIds, const QVariantList &removeTagIds);
    /// Creates a tag on the server (it assigns the id), then assigns it to the files.
    Q_INVOKABLE void createTag(const QString &name, const QVariantList &fileIds);
    /// For each tag id, how many of these files carry it.
    Q_INVOKABLE QVariantMap tagUsage(const QVariantList &fileIds);

Q_SIGNALS:
    void stateChanged();
    void personRenamed(const QString &name, const QString &newName);
    void tagCreated(qint64 tagId, const QString &name);

private:
    explicit Discover(Session *session);
    void begin();
    void end();
    QString recognizeKey() const;
    void keyUsed(const QString &key);

    QPointer<Session> m_session;
    QString m_recognizeKey;
    double m_recognizeKeyAt = 0;
    int m_peopleState = PeopleUnknown;
    int m_running = 0;
    bool m_labelsRunning = false;
    double m_lastLabelRun = 0;
    QTimer m_timer;
};

} // namespace ncp::core
