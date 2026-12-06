// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Folder rules (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.4): the rules of this device (Settings › Organize), their
// log, and the runner. Rules run after each sync (at most every 2 minutes; "Run Rules Now" forces one), on a worker
// thread: the planner picks the photos, the actions go through the outbox (moves into date folders, album additions;
// albums are created when missing), and every run is logged. One device at a time: before acting, the runner takes the
// lease
// `/.nextcloud-photos/folder-rules.lock` in the user's files (the Apple app's lease: holder, device, expiry 10 minutes)
// with a conditional write, and releases it afterwards.

#pragma once

#include "core/FolderRuleRunner.h"
#include "core/Session.h"
#include "domain/FolderRule.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariantList>

namespace ncp::ui {

class FolderRuleModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// [{id, name, enabled, folder, includeSubfolders, action, album, pattern, includesExisting, createdAt, summary}]
    Q_PROPERTY(QVariantList rules READ rules NOTIFY rulesChanged)
    /// [{ranAt, ruleName, count, device, error}], newest first.
    Q_PROPERTY(QVariantList log READ log NOTIFY logChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)

public:
    explicit FolderRuleModel(QObject *parent = nullptr);
    QVariantList rules() const { return m_rules; }
    QVariantList log() const { return m_log; }
    bool running() const { return m_running; }

    /// Saves a rule (a new one when `id` is empty); returns its id.
    Q_INVOKABLE QString saveRule(const QVariantMap &rule);
    Q_INVOKABLE void removeRule(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool enabled);
    /// How many photos the rule would act on now.
    Q_INVOKABLE int preview(const QVariantMap &rule);
    Q_INVOKABLE void runNow();
    /// The folders below the Photos folder that the index knows (for the folder field).
    Q_INVOKABLE QStringList knownFolders(int limit = 200);

Q_SIGNALS:
    void sessionChanged();
    void rulesChanged();
    void logChanged();
    void runningChanged();
    void message(const QString &text);

private:
    void reload();
    void run(bool forced);
    void onFinished(int count, const QString &error);
    QString holderId() const;
    static domain::FolderRule fromMap(const QVariantMap &map);

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    /// The session's runner (its child: it works on the session's store).
    QPointer<core::FolderRuleRunner> m_runner;
    bool m_forced = false;
    QVariantList m_rules;
    QVariantList m_log;
    bool m_running = false;
    bool m_wasSyncing = false;
    double m_lastRun = 0;
};

} // namespace ncp::ui
