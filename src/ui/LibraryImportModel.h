// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Import Library… window's state (SPEC-2026-11-27 §7.1 row §15.7, Apple §15.7): what the user picked, the plan ("4
// 120 photos and videos from Google Photos and iCloud Photos, 3 albums"), the destination, the running import with
// pause and resume, and the "Welcome home" summary. The work runs on a thread of its own (`backup::LibraryImportJob`);
// an import that did not finish is offered again after a relaunch ("Resume Import").

#pragma once

#include "backup/LibraryImportJob.h"
#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QThread>
#include <QVariantMap>

namespace ncp::ui {

class LibraryImportModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// `start`, `scanning`, `ready`, `running`, `paused`, `done`.
    Q_PROPERTY(QString phase READ phase NOTIFY phaseChanged)
    Q_PROPERTY(QStringList sources READ sources NOTIFY sourcesChanged)
    Q_PROPERTY(QVariantMap plan READ plan NOTIFY planChanged)
    Q_PROPERTY(QVariantMap progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QVariantMap result READ result NOTIFY resultChanged)
    Q_PROPERTY(QString destination READ destination WRITE setDestination NOTIFY destinationChanged)
    Q_PROPERTY(bool byYear READ byYear WRITE setByYear NOTIFY destinationChanged)
    /// The destination is outside the folders the timeline shows.
    Q_PROPERTY(bool outsideTimeline READ outsideTimeline NOTIFY destinationChanged)
    Q_PROPERTY(QString error READ error NOTIFY phaseChanged)
    /// An import of an earlier session that did not finish: {sources, destination, createdAt}.
    Q_PROPERTY(QVariantMap unfinished READ unfinished NOTIFY unfinishedChanged)
    Q_PROPERTY(bool zipAvailable READ zipAvailable CONSTANT)

public:
    explicit LibraryImportModel(QObject *parent = nullptr);
    ~LibraryImportModel() override;

    QString phase() const { return m_phase; }
    QStringList sources() const { return m_sources; }
    QVariantMap plan() const { return m_plan; }
    QVariantMap progress() const { return m_progress; }
    QVariantMap result() const { return m_result; }
    QString destination() const { return m_destination; }
    void setDestination(const QString &destination);
    bool byYear() const { return m_byYear; }
    void setByYear(bool value);
    bool outsideTimeline() const;
    QString error() const { return m_error; }
    QVariantMap unfinished() const { return m_unfinished; }
    bool zipAvailable() const;

    /// Adds folders or ZIP files (paths or `file:` URLs) and plans again.
    Q_INVOKABLE void addSources(const QVariantList &pathsOrUrls);
    Q_INVOKABLE void removeSource(int index);
    Q_INVOKABLE void clearSources();
    Q_INVOKABLE void start();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    /// Picks the unfinished import's files again and plans them (the journal skips what is done).
    Q_INVOKABLE void resumeUnfinished();
    Q_INVOKABLE void discardUnfinished();
    /// Back to the start page.
    Q_INVOKABLE void reset();
    Q_INVOKABLE void openReport() const;
    /// The text of a skip reason.
    Q_INVOKABLE QString reasonText(const QString &reason) const;

Q_SIGNALS:
    void sessionChanged();
    void phaseChanged();
    void sourcesChanged();
    void planChanged();
    void progressChanged();
    void resultChanged();
    void destinationChanged();
    void unfinishedChanged();
    // To the job
    void scanRequested(const ncp::backup::LibraryImportOptions &options);
    void runRequested();

private:
    void setPhase(const QString &phase, const QString &error = {});
    void rescan();
    void loadUnfinished();
    backup::LibraryImportOptions options() const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    QThread m_thread;
    backup::LibraryImportJob *m_job = nullptr;
    QString m_phase = QStringLiteral("start");
    QString m_error;
    QStringList m_sources;
    QVariantMap m_plan;
    QVariantMap m_progress;
    QVariantMap m_result;
    QString m_destination;
    bool m_byYear = true;
    bool m_startAfterScan = false;
    QVariantMap m_unfinished;
};

} // namespace ncp::ui
