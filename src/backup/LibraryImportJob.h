// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Running an import (SPEC-2026-11-27 §7.1 row §15.7, Apple §15.7 "Nothing twice", "Metadata", "Where", "Running",
// "Welcome home"): for each photo of the plan, oldest first, the server is asked for the photos of that day (one SEARCH
// per day, as the backup does) and the backup matcher decides whether it is there already (`BackupMatcher::match`),
// then the import's own rules (same name and size; Apple's minute times). New photos are uploaded unchanged with
// `net::Uploader`, the capture time as `X-OC-MTime`, into `<destination>/<service>/<year>` (hidden ones into the
// archive); then favourite, caption (a file comment), position (a PROPPATCH where the server edits metadata and the
// file has none) and albums (created when missing). Photos already there still get the export's favourite and albums. A
// journal per plan in the account database makes it resumable (pause, quit, crash); a file is unpacked when its upload
// starts (free space checked first). memory-perf: three uploads run at a time (as the Apple app's), on a pool of their
// own; matching, unpacking, the favourite, caption, albums and the journal stay on the job's thread, in plan order of
// completion. Lives on its own thread; blocking network calls. Ported in spirit from photos-apple:
// PhotosBackup/Import/LibraryImporter.swift, ImportMatcher.swift.

#pragma once

#include "BackupMatcher.h"
#include "LibraryImportPlan.h"
#include "net/Client.h"

#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QVariantMap>

#include <algorithm>
#include <atomic>
#include <memory>

namespace ncp::store {
class AccountStore;
}

namespace ncp::backup {

struct LibraryImportOptions
{
    /// What the user picked (folders, ZIP files).
    QStringList sources;
    /// The base folder (`/Photos`); photos go to `<destination>/<service>/<year>`.
    QString destination;
    /// Year folders below the service's folder.
    bool byYear = true;
    net::ServerConnection connection;
    ServerFeatures features;
    QString databasePath;
    /// Where ZIP entries are unpacked one at a time, and where the report is written.
    QString scratchDirectory;
    QString reportDirectory;
};

/// The import's own rules beyond the backup matcher (pure, for tests).
namespace LibraryImportMatcher {
enum class Rule { BackupRules, NameAndSize, SameMinute };
QString toString(Rule rule);
/// The name without extension, case and the ` (2)` the server adds to a name that was taken.
QString stem(const QString &name);
/// A photo of an export as the backup matcher sees a device file (edited copies are an edited rendition).
LocalResource resource(const LibraryImportItem &item, double time);
/// The server photo that is this item, and by which rule; `time` is the export's time or the file's own.
std::optional<std::pair<RemoteCandidate, Rule>> match(const LibraryImportItem &item, double time, bool timeToTheMinute,
                                                       const std::vector<RemoteCandidate> &candidates);
} // namespace LibraryImportMatcher

/// memory-perf: which uploads may run side by side (Apple's LibraryImporter: three). Two files with the same name for
/// the same folder never run at once: the second would find the first's name taken (412) and, with the same size, take
/// it for its own lost answer. Pure, for tests.
class LibraryImportLanes
{
public:
    explicit LibraryImportLanes(int lanes = 3)
        : m_lanes(std::max(1, lanes))
    {
    }
    int lanes() const { return m_lanes; }
    int running() const { return int(m_running.size()); }
    bool full() const { return running() >= m_lanes; }
    /// Whether an upload of `name` into `folder` is running.
    bool busy(const QString &folder, const QString &name) const { return m_running.contains(key(folder, name)); }
    bool canStart(const QString &folder, const QString &name) const { return !full() && !busy(folder, name); }
    void start(const QString &folder, const QString &name) { m_running.insert(key(folder, name)); }
    void finish(const QString &folder, const QString &name) { m_running.remove(key(folder, name)); }

    static QString key(const QString &folder, const QString &name) { return (folder + u'/' + name).toCaseFolded(); }

private:
    int m_lanes;
    QSet<QString> m_running;
};

class LibraryImportJob : public QObject
{
    Q_OBJECT
public:
    explicit LibraryImportJob(QObject *parent = nullptr);
    ~LibraryImportJob() override;

    /// Thread-safe: stops after the current file (an upload in progress is cancelled and resumes next time).
    void requestStop();

public Q_SLOTS:
    /// Opens the files and plans; emits `planned`.
    void scan(const ncp::backup::LibraryImportOptions &options);
    /// Runs the plan of the last scan; emits `progress` and `finished`.
    void run();

Q_SIGNALS:
    void planned(const QVariantMap &summary);
    void progress(const QVariantMap &state);
    /// `stopped` when paused or interrupted (resumable); `error` says why it stopped early.
    void finished(const QVariantMap &summary, bool stopped, const QString &error);

private:
    struct Counters;
    QVariantMap planSummary() const;
    QVariantMap summary(const Counters &counters) const;
    QString destinationFolder(const LibraryImportItem &item, double time) const;
    void writeReport(const QVariantMap &summary) const;
    store::AccountStore &store();

    LibraryImportOptions m_options;
    std::unique_ptr<LibraryImportFiles> m_files;
    LibraryImportPlan m_plan;
    QStringList m_problems;
    std::unique_ptr<store::AccountStore> m_store;
    std::atomic<bool> m_stop{false};
    net::CancelTokenPtr m_cancel;
    QThreadPool m_uploadPool; // memory-perf: three uploads at a time (Apple §15.7)
};

} // namespace ncp::backup

Q_DECLARE_METATYPE(ncp::backup::LibraryImportOptions)
