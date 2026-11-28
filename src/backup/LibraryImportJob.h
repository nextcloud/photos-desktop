// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Running an import (SPEC §7.1 row §15.7, Apple §15.7 "Nothing twice", "Metadata", "Where", "Running", "Welcome home"):
// for each photo of the plan, oldest first, the server is asked for the photos of that day (one SEARCH per day, as the
// backup does) and the backup matcher decides whether it is there already (`BackupMatcher::match`), then the import's
// own rules (same name and size; Apple's minute times). New photos are uploaded unchanged with `net::Uploader`, the
// capture time as `X-OC-MTime`, into `<destination>/<service>/<year>` (hidden ones into the archive); then favourite,
// caption (a file comment), position (a PROPPATCH where the server edits metadata and the file has none) and albums
// (created when missing). Photos already there still get the export's favourite and albums. A journal per plan in the
// account database makes it resumable (pause, quit, crash); one file at a time is unpacked (free space checked first).
// Lives on its own thread; blocking network calls.
// Ported in spirit from photos-apple: PhotosBackup/Import/LibraryImporter.swift, ImportMatcher.swift.

#pragma once

#include "BackupMatcher.h"
#include "LibraryImportPlan.h"
#include "net/Client.h"

#include <QObject>
#include <QVariantMap>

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
};

} // namespace ncp::backup

Q_DECLARE_METATYPE(ncp::backup::LibraryImportOptions)
