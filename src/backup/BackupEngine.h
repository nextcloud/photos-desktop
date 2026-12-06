// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The backup engine (SPEC §7.17): one pass walks the sources, brings the ledger up to date (SHA-256, capture time),
// runs the duplicate protection (layers 1–5, §8.1.4) and uploads what the server does not have. Lives on its own
// thread (the "hashing/backup thread" of §4.4); every call blocks that thread only. Device imports (§8.2) go through
// the same ledger, matcher and uploader. Ported in spirit from photos-apple: PhotosBackup/BackupEngine*.swift.

#pragma once

#include "BackupLedger.h"
#include "BackupSettings.h"
#include "LocalFiles.h"
#include "MtpBackend.h"
#include "model/Model.h"
#include "net/Client.h"
#include "net/Uploader.h"
#include "store/SyncEngine.h"

#include <QMetaType>
#include <QMutex>
#include <QObject>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

namespace ncp::store {
class AccountStore;
}

namespace ncp::backup {

class BackupRemote;

/// Progress for the UI (SPEC §7.17.5, Apple §7.18.7).
struct BackupStatus
{
    enum class Phase {
        Off,
        Idle,
        Scanning,
        Reconciling,
        /// First run: the reconciliation is through, the user confirms "Already on your server: N · Will upload: M".
        AwaitingConfirmation,
        Uploading,
        Paused,
        UpToDate,
        /// The pass ran to its end, but some files could not be uploaded.
        Incomplete,
        Failed
    };
    Phase phase = Phase::Idle;
    int done = 0;
    int total = 0;
    /// The file being uploaded or checked.
    QString currentName;
    QString currentPath;
    /// Bytes of the current file sent so far (chunked uploads).
    qint64 currentSent = 0;
    qint64 currentSize = 0;
    /// Pause reason or error for the user.
    QString message;
    /// Problems only the user can fix (the pass stopped): "unauthorized", "insufficientStorage", "forbidden",
    /// "serverTrust", "localStorage" (the app's own database could not be read or written: a full disk).
    QString blocker;
    int uploadedThisPass = 0;
    /// First run summary.
    int alreadyOnServer = 0;
    int willUpload = 0;
    BackupLedger::Counts counts;
    double lastRun = 0;
    /// The engine wants another pass after this many seconds (files still being copied, server unreachable); 0: none.
    int retryIn = 0;

    bool isRunning() const { return phase == Phase::Scanning || phase == Phase::Reconciling || phase == Phase::Uploading; }
};

/// A device import (SPEC §7.18): the chosen files of a card or camera.
struct ImportRequest
{
    QString deviceId;
    QString root;
    QStringList relativePaths;
    /// Destination base folder (subfolders from the backup settings apply below it).
    QString folder;
    /// Optional album to add the imported photos to (created when missing).
    QString albumName;
    bool deleteAfterUpload = false;
    /// capture: a camera or phone over MTP/PTP: its files, copied to `root` (a staging folder) before their upload.
    MtpDevice mtpDevice;
    std::vector<MtpFile> mtpFiles;
    /// Relative path (the ledger's, as the device names it) → the file to upload, when it is not `root/relativePath`
    /// (staged MTP files, whose local names are made safe).
    QHash<QString, QString> localPaths;
};

struct ImportResult
{
    QString deviceId;
    int uploaded = 0;
    int alreadyThere = 0;
    int failed = 0;
    /// "Delete from the device after import": moved to the trash.
    int deleted = 0;
    /// Kept on the device: the server copy could not be verified by content (SPEC-2026-11-27 §8.1.6).
    int keptUnverified = 0;
    /// Kept on the device: it could not be moved to the trash (never deleted outright instead).
    int trashFailed = 0;
    QString error;
};

class BackupEngine : public QObject
{
    Q_OBJECT
public:
    BackupEngine(QString databasePath, net::ServerConnection connection, ServerFeatures features, QStringList excludedRoots);
    ~BackupEngine() override;

    /// From any thread.
    void cancel();
    /// The model's pause conditions (user pause, metered network, battery, offline); checked before each upload.
    void setPaused(bool paused, const QString &reason);
    bool isPaused() const { return m_paused.load(); }

    /// Not-yet-checked files are re-asked after this long (Apple §7.18.3).
    static constexpr double recheckSeconds = 7 * 24 * 3600;
    /// Files per reconciliation round (Apple §7.18.4).
    static constexpr int batchSize = 200;
    /// Files above this size go in chunks (chunking v2, resumable); smaller ones in one PUT.
    static constexpr qint64 chunkThreshold = 100LL * 1024 * 1024;
    /// Layer 5 (destination check) and the upload of one file: the file at `<folder>/<fileName>` with the same size
    /// is taken as this one (`alreadyThere`); a different file there gives "name (n).ext"; names in `reserved` (this
    /// pass's other uploads) are skipped, and the chosen name is added. Throws `net::NetworkError`.
    static net::UploadedFile uploadChecked(const net::Uploader &uploader, const QString &localPath, const QString &folder,
                                           const QString &fileName, qint64 size, double captureTime, const QString &sha256,
                                           QSet<QString> &reserved, const net::Uploader::Progress &progress = {});
    /// How files leave a card after a verified import; `QFile::moveToTrash` unless a test sets another.
    void setMoveToTrash(std::function<bool(const QString &)> moveToTrash) { m_moveToTrash = std::move(moveToTrash); }
    /// Back-off after a failure: 2^attempts minutes, at most 6 h.
    static double retryDelay(int attempts);
    /// Passes in a row that ask for another one soon because files are still being written.
    static constexpr int maxUnstableRetries = 30;

public Q_SLOTS:
    void updateSettings(const ncp::backup::BackupSettings &settings);
    void updateFeatures(const ncp::ServerFeatures &features);
    /// One pass. `force` (Back up now, Try again) asks the server again and retries failures at once.
    void runPass(bool force);
    void importFiles(const ncp::backup::ImportRequest &request);
    /// "Back Up Now" on a selection (Apple §21.1.1): these files (`sourceId\nrelativePath`) go first in the next pass,
    /// failed ones without waiting for their back-off; forgotten once uploaded.
    void prioritize(const QStringList &keys);
    /// Forgets the rows of a removed source that are not on the server.
    void forgetSource(const QString &sourceId);

Q_SIGNALS:
    void statusChanged(const ncp::backup::BackupStatus &status);
    /// The ledger changed (lists in the UI).
    void ledgerChanged();
    void uploaded(qint64 fileId, const QString &path);
    void importProgress(const QString &deviceId, int done, int total, const QString &currentName);
    void importFinished(const ncp::backup::ImportResult &result);
    void unauthorized();

private:
    struct Work
    {
        LedgerEntry entry;
        QString absolutePath;
        QStringList sidecars;
    };
    enum class Outcome { Continue, Stop };

    void open();
    void publish(bool force = false);
    void runPassNow(bool force);
    void importNow(const ImportRequest &request, ImportResult &result);
    bool deferWhileBusy(std::function<void()> work);
    void runDeferred();
    /// A pass after the current work; several requests make one pass.
    void queuePass(bool force);
    /// Takes the settings and features that waited for the work to end; true when there were new settings.
    bool takeWaiting();
    /// The account database failed (`store::SqlError`): the pass ends as failed with the "localStorage" blocker.
    void storageFailed(const QString &detail);
    std::optional<Work> evaluate(const LocalFile &file, const LedgerEntry *row, const BackupSource &source,
                                 bool *unstable, bool checkStable = true);
    void hashLayer(std::vector<Work> &work);
    void reconcile(std::vector<Work *> &batch, bool force);
    Outcome upload(Work &work, const QString &folderBase);
    /// One import of files below `request.root`; false when it stopped (cancel, server, error in `result`).
    bool importBatch(const ImportRequest &request, ImportResult &result);
    Outcome handleError(Work &work, const std::exception &error);
    /// Layer 5 and the upload of one file through the app's one uploader (`net::Uploader`).
    net::UploadedFile uploadFile(const QString &localPath, const QString &folder, const QString &fileName, qint64 size,
                                 double captureTime, const QString &sha256, const net::Uploader::Progress &progress);
    void indexUploaded(FileId fileId);
    void finishPass();
    void refreshCounts();
    bool cancelled() const { return m_cancelled.load(); }

    QString m_databasePath;
    net::ServerConnection m_connection;
    ServerFeatures m_features;
    QStringList m_excludedRoots;
    BackupSettings m_settings;
    std::unique_ptr<store::AccountStore> m_store;
    std::unique_ptr<BackupLedger> m_ledger;
    std::unique_ptr<BackupRemote> m_remote;
    std::unique_ptr<net::Uploader> m_uploader;
    QSet<QString> m_createdFolders;
    /// A pass or import runs (calls arriving through nested event loops wait in `m_deferred`).
    bool m_busy = false;
    bool m_passPending = false;
    bool m_passForce = false;
    std::vector<std::function<void()>> m_deferred;
    /// A queued call that runs `m_deferred` is on its way.
    bool m_drainQueued = false;
    /// Settings and server features that arrived while a pass or import ran (the last ones count); taken when it is
    /// done. A running pass stops before its next file when settings wait.
    std::optional<BackupSettings> m_nextSettings;
    std::optional<ServerFeatures> m_nextFeatures;
    /// Failed files are tried again without waiting for their back-off (a forced pass, an import).
    bool m_retryAll = false;
    /// "Back Up Now" on a selection (Apple §21.1.1): `sourceId\nrelativePath` of files that go first.
    QSet<QString> m_prioritized;
    net::CancelTokenPtr m_cancel;
    std::atomic<bool> m_cancelled{false};
    std::function<bool(const QString &)> m_moveToTrash;
    /// Owned by `setPaused` (any thread); an import does not change it.
    std::atomic<bool> m_paused{false};
    /// An import the user started is uploading (engine thread only): it goes on while the backup is paused.
    bool m_userImport = false;
    mutable QMutex m_mutex;
    QString m_pauseReason;
    BackupStatus m_status;
    qint64 m_lastPublish = 0;
    QHash<QString, QSet<QString>> m_reservedNames;
    /// Files not yet stable (`sourceId\nrelativePath` → size, mtime) in this pass and the previous one.
    QHash<QString, std::pair<qint64, double>> m_unstableNow;
    QHash<QString, std::pair<qint64, double>> m_unstableBefore;
    int m_unstablePasses = 0;
    /// Server files the reconciliation matched in this pass (layer 4): one is not the copy of two different files.
    BackupMatcher::Index::Claims m_claimed;
};

} // namespace ncp::backup

Q_DECLARE_METATYPE(ncp::backup::BackupStatus)
Q_DECLARE_METATYPE(ncp::backup::BackupSettings)
Q_DECLARE_METATYPE(ncp::backup::ImportRequest)
Q_DECLARE_METATYPE(ncp::backup::ImportResult)
