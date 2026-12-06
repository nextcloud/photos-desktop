// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosBackup/BackupEngine.swift, BackupEngine+Scan.swift,
// BackupEngine+Rounds.swift, BackupEngine+Upload.swift, DeviceFreeUp.swift (verification before deleting).

#include "BackupEngine.h"
#include "BackupRemote.h"
#include "CaptureFreeUp.h"

#include "net/PhotosApi.h"
#include "net/Uploader.h"
#include "store/AccountStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutexLocker>
#include <QScopeGuard>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcBackup, "ncp.backup")

using namespace Qt::StringLiterals;

namespace ncp::backup {

using net::NetworkError;

namespace {
double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

QString deviceSourceId(const QString &deviceId)
{
    return deviceId.startsWith(u"device:") ? deviceId : u"device:"_s + deviceId;
}
} // namespace

BackupEngine::BackupEngine(QString databasePath, net::ServerConnection connection, ServerFeatures features,
                           QStringList excludedRoots)
    : m_databasePath(std::move(databasePath))
    , m_connection(std::move(connection))
    , m_features(std::move(features))
    , m_excludedRoots(std::move(excludedRoots))
    , m_cancel(std::make_shared<net::CancelToken>())
{
    qRegisterMetaType<BackupStatus>();
    qRegisterMetaType<BackupSettings>();
    qRegisterMetaType<ImportRequest>();
    qRegisterMetaType<ImportResult>();
    qRegisterMetaType<ServerFeatures>();
}

BackupEngine::~BackupEngine() = default;

void BackupEngine::cancel()
{
    m_cancelled.store(true);
    m_cancel->cancel();
}

void BackupEngine::setPaused(bool paused, const QString &reason)
{
    QMutexLocker lock(&m_mutex);
    m_paused.store(paused);
    m_pauseReason = reason;
}

double BackupEngine::retryDelay(int attempts)
{
    return std::min(std::pow(2.0, std::clamp(attempts, 0, 20)) * 60.0, 6.0 * 3600.0);
}

void BackupEngine::open()
{
    if (m_store)
        return;
    // This thread's own connection to the account database (SPEC §4.2: readers and the writer have their own).
    m_store = std::make_unique<store::AccountStore>(m_databasePath);
    m_ledger = std::make_unique<BackupLedger>(m_store->db());
    m_remote = std::make_unique<BackupRemote>(m_connection, m_features, m_cancel);
    m_uploader = std::make_unique<net::Uploader>(m_connection, m_cancel);
    m_uploader->chunkThreshold = chunkThreshold;
}

void BackupEngine::updateSettings(const BackupSettings &settings)
{
    // A pass or import reads `m_settings` all the way, also across its waits for the server — and those waits deliver
    // this call. The new settings are taken once the work stopped (`takeWaiting`), before anything else that waits: a
    // backup pass stops before its next file and starts again with them, an import the user started runs to its end.
    if (m_busy) {
        if (m_nextSettings || settings != m_settings)
            m_nextSettings = settings;
        return;
    }
    m_settings = settings;
}

void BackupEngine::updateFeatures(const ServerFeatures &features)
{
    // `m_remote` may be in the middle of a request, whose wait delivers this call: replaced once the work is done
    // (`takeWaiting`).
    if (m_busy) {
        m_nextFeatures = features;
        return;
    }
    m_features = features;
    if (m_remote)
        m_remote = std::make_unique<BackupRemote>(m_connection, m_features, m_cancel);
}

bool BackupEngine::takeWaiting()
{
    // Only between two pieces of work (`m_busy` is off): nothing reads the settings or uses `m_remote` now.
    if (m_nextFeatures)
        updateFeatures(*std::exchange(m_nextFeatures, std::nullopt));
    if (!m_nextSettings)
        return false;
    m_settings = *std::exchange(m_nextSettings, std::nullopt);
    return true;
}

void BackupEngine::prioritize(const QStringList &keys)
{
    for (const auto &key : keys)
        m_prioritized.insert(key);
}

void BackupEngine::forgetSource(const QString &sourceId)
{
    if (deferWhileBusy([this, sourceId] { forgetSource(sourceId); }))
        return;
    try {
        open();
        m_ledger->removeSource(sourceId);
        refreshCounts();
    } catch (const store::SqlError &error) {
        storageFailed(error.message());
        return;
    }
    publish(true);
    Q_EMIT ledgerChanged();
}

void BackupEngine::refreshCounts()
{
    QStringList ids;
    for (const auto &source : m_settings.sources)
        ids.append(source.id);
    m_status.counts = ids.isEmpty() ? BackupLedger::Counts{} : m_ledger->counts(ids);
}

void BackupEngine::storageFailed(const QString &detail)
{
    // The app's own database on this computer (a full disk, a locked or damaged file): nothing the server has to do
    // with and nothing that is different a moment later. No retry is asked for; the model's periodic pass looks again.
    qCWarning(lcBackup) << "backup database error:" << detail;
    m_status.phase = BackupStatus::Phase::Failed;
    m_status.blocker = u"localStorage"_s;
    m_status.message =
        tr("Nextcloud Photos could not write to its database on this computer. Check that the disk is not full.");
    m_status.retryIn = 0;
    m_status.currentName.clear();
    m_status.currentPath.clear();
    publish(true);
}

void BackupEngine::publish(bool force)
{
    const qint64 t = QDateTime::currentMSecsSinceEpoch();
    if (!force && t - m_lastPublish < 200)
        return;
    m_lastPublish = t;
    Q_EMIT statusChanged(m_status);
}

std::optional<BackupEngine::Work> BackupEngine::evaluate(const LocalFile &file, const LedgerEntry *row,
                                                         const BackupSource &source, bool *unstable, bool checkStable)
{
    if (row && row->size == file.size && std::abs(row->mtime - file.mtime) < 0.001) {
        if (row->isDone())
            return std::nullopt;
        const bool onlineSkip = row->state == LedgerState::Skipped && row->lastError == SkipReason::onlineOnly;
        const bool dateSkip = row->state == LedgerState::Skipped && row->lastError == SkipReason::excludedByDate;
        if (onlineSkip && file.onlineOnly && !source.allowOnlineOnly)
            return std::nullopt;
        if (dateSkip && m_settings.since && row->captureTime.value_or(row->mtime) < *m_settings.since)
            return std::nullopt;
        if (row->state == LedgerState::Pending || row->state == LedgerState::Failed) {
            if (m_settings.since && row->captureTime.value_or(row->mtime) < *m_settings.since) {
                LedgerEntry skipped = *row;
                skipped.state = LedgerState::Skipped;
                skipped.lastError = SkipReason::excludedByDate;
                m_ledger->upsert(skipped);
                return std::nullopt;
            }
            if (!row->sha256.isEmpty())
                return Work{*row, file.absolutePath, file.sidecars};
            // Never hashed (the file could not be read): read again below — after its back-off, not in every pass.
            if (row->state == LedgerState::Failed && !m_retryAll &&
                !m_prioritized.contains(file.sourceId + u'\n' + file.relativePath) &&
                now() - row->updatedAt < retryDelay(row->attempts))
                return std::nullopt;
        }
        if (dateSkip && !row->sha256.isEmpty()) {
            LedgerEntry pending = *row;
            pending.state = LedgerState::Pending;
            pending.lastError.clear();
            m_ledger->upsert(pending);
            return Work{pending, file.absolutePath, file.sidecars};
        }
        // An online-only file that may now be read: looked at again below.
    }
    if (checkStable && !LocalFiles::isStable(file.mtime, now())) {
        // A modification time in the future (a camera's or another computer's wrong clock) never gets 10 seconds old:
        // such a file is taken once the previous pass saw it with the same size and time.
        const QString key = file.sourceId + u'\n' + file.relativePath;
        const auto seen = m_unstableBefore.constFind(key);
        const bool settled = file.mtime > now() && seen != m_unstableBefore.constEnd() && seen->first == file.size &&
                             seen->second == file.mtime;
        if (!settled) {
            m_unstableNow.insert(key, {file.size, file.mtime});
            *unstable = true;
            return std::nullopt;
        }
    }
    LedgerEntry entry;
    entry.sourceId = file.sourceId;
    entry.relativePath = file.relativePath;
    entry.size = file.size;
    entry.mtime = file.mtime;
    entry.kind = file.kind;
    entry.updatedAt = now();
    // Layer 2: the desktop client uploads what lies in its sync folders.
    if (file.syncedByDesktopClient) {
        entry.state = LedgerState::Matched;
        entry.matchedBy = MatchReason::DesktopClient;
        m_ledger->upsert(entry);
        return std::nullopt;
    }
    if (file.onlineOnly && !source.allowOnlineOnly) {
        entry.state = LedgerState::Skipped;
        entry.lastError = SkipReason::onlineOnly;
        m_ledger->upsert(entry);
        return std::nullopt;
    }
    m_status.currentName = file.name();
    publish();
    entry.sha256 = LocalFiles::sha256(file.absolutePath, &m_cancelled);
    if (entry.sha256.isEmpty()) {
        if (cancelled())
            return std::nullopt;
        entry.state = LedgerState::Failed;
        entry.attempts = row ? row->attempts + 1 : 1;
        entry.lastError = tr("The file could not be read.");
        m_ledger->upsert(entry);
        return std::nullopt;
    }
    const MediaInfo info = MediaInfo::read(file.absolutePath, file.kind, file.mtime);
    entry.captureTime = info.captureTime;
    entry.pixelWidth = info.pixelWidth;
    entry.pixelHeight = info.pixelHeight;
    if (m_settings.since && info.captureTime < *m_settings.since) {
        entry.state = LedgerState::Skipped;
        entry.lastError = SkipReason::excludedByDate;
        m_ledger->upsert(entry);
        return std::nullopt;
    }
    // Layer 1: the same content was uploaded or matched before (renamed or moved within the sources). Only a row whose
    // server copy is known by content makes this one `ownUpload`; a row matched by name, size or time passes its
    // reason on (no upload, but never a reason to delete the local file).
    if (const auto done = m_ledger->doneBySha(entry.sha256)) {
        entry.state = LedgerState::Matched;
        entry.matchedBy = CaptureFreeUp::isVerifiable(*done) ? MatchReason::OwnUpload : done->matchedBy;
        entry.serverPath = done->serverPath;
        entry.serverFileId = done->serverFileId;
        entry.serverEtag = done->serverEtag;
        m_ledger->upsert(entry);
        return std::nullopt;
    }
    entry.state = LedgerState::Pending;
    if (row && row->sha256 == entry.sha256)
        entry.checkedAt = row->checkedAt;
    m_ledger->upsert(entry);
    return Work{entry, file.absolutePath, file.sidecars};
}

void BackupEngine::hashLayer(std::vector<Work> &work)
{
    // Layer 3: the companion's content hashes (SERVER-COMPANION §S3).
    if (!m_remote->hasHashLookup() || work.empty())
        return;
    QStringList hashes;
    for (const auto &w : work)
        hashes.append(w.entry.sha256);
    QHash<QString, RemoteCandidate> found;
    try {
        found = m_remote->lookupHashes(hashes);
    } catch (const NetworkError &error) {
        qCInfo(lcBackup) << "hash lookup failed:" << error.description();
        return;
    }
    for (auto &w : work) {
        const auto it = found.constFind(w.entry.sha256.toLower());
        if (it == found.constEnd())
            continue;
        w.entry.state = LedgerState::Matched;
        w.entry.matchedBy = MatchReason::ServerHash;
        w.entry.serverPath = it->path;
        w.entry.serverFileId = it->fileId;
        w.entry.updatedAt = now();
        m_ledger->upsert(w.entry);
    }
    std::erase_if(work, [](const Work &w) { return w.entry.isDone(); });
}

void BackupEngine::reconcile(std::vector<Work *> &batch, bool force)
{
    // Layer 4: one SEARCH for the batch's time span, matched locally with Apple's rules.
    std::vector<Work *> toCheck;
    const double t = now();
    for (Work *w : batch) {
        if (force || !w->entry.checkedAt || t - *w->entry.checkedAt > recheckSeconds)
            toCheck.push_back(w);
    }
    if (toCheck.empty())
        return;
    double start = std::numeric_limits<double>::max(), end = std::numeric_limits<double>::lowest();
    std::vector<LocalResource> locals;
    for (Work *w : batch) {
        const auto r = w->entry.resource();
        start = std::min(start, r.createdAt);
        end = std::max(end, r.createdAt);
        locals.push_back(r);
    }
    const auto candidates = m_remote->candidates(start - 2, end + 2);
    // One server file is the copy of one local file (or of several with the same content) in the whole pass.
    BackupMatcher::Index index(candidates, locals, &m_claimed);
    for (Work *w : toCheck) {
        if (const auto match = index.match(w->entry.resource())) {
            w->entry.state = LedgerState::Matched;
            w->entry.matchedBy = match->reason;
            w->entry.serverPath = match->candidate.path;
            w->entry.serverFileId = match->candidate.fileId;
        } else {
            w->entry.checkedAt = t;
        }
        w->entry.updatedAt = t;
        m_ledger->upsert(w->entry);
    }
}

// Waiting for the server runs a local event loop (net::HttpClient, net::Uploader), which also delivers queued calls
// to this object: a pass asked while one runs would start inside it and upload the same files again. Work asked
// meanwhile waits and runs after the current call.
bool BackupEngine::deferWhileBusy(std::function<void()> work)
{
    if (!m_busy)
        return false;
    m_deferred.push_back(std::move(work));
    return true;
}

void BackupEngine::runDeferred()
{
    if (m_deferred.empty() || m_drainQueued)
        return;
    m_drainQueued = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            // Everything that waited, in the order it was asked. A pass or import among it is busy again while it runs
            // (what arrives then waits for the next round, which it asks for itself when it is done).
            m_drainQueued = false;
            while (!m_busy && !m_deferred.empty()) {
                auto next = std::move(m_deferred.front());
                m_deferred.erase(m_deferred.begin());
                next();
            }
        },
        Qt::QueuedConnection);
}

void BackupEngine::queuePass(bool force)
{
    // Folded into one pass after the current work (forced if any request was).
    m_passForce = m_passForce || force;
    if (m_passPending)
        return;
    m_passPending = true;
    m_deferred.push_back([this] {
        const bool forced = std::exchange(m_passForce, false);
        m_passPending = false;
        runPass(forced);
    });
}

void BackupEngine::runPass(bool force)
{
    if (m_busy) {
        queuePass(force);
        return;
    }
    m_busy = true;
    try {
        runPassNow(force);
    } catch (const store::SqlError &error) {
        storageFailed(error.message());
    }
    // However the pass ended (an error, new settings), it does not go on saying that it runs. A cancelled engine is on
    // its way out and says nothing more.
    if (m_status.isRunning() && !cancelled()) {
        m_status.phase = BackupStatus::Phase::Idle;
        publish(true);
    }
    m_busy = false;
    // Settings that arrived meanwhile: the pass runs again with them.
    if (takeWaiting())
        queuePass(force);
    runDeferred();
}

void BackupEngine::runPassNow(bool force)
{
    if (cancelled())
        return;
    open();
    m_retryAll = force;
    m_status.uploadedThisPass = 0;
    m_status.retryIn = 0;
    m_status.blocker.clear();
    m_status.message.clear();
    if (!m_settings.enabled || m_settings.sources.isEmpty()) {
        m_status.phase = BackupStatus::Phase::Off;
        refreshCounts();
        publish(true);
        return;
    }
    m_status.phase = BackupStatus::Phase::Scanning;
    m_status.done = m_status.total = 0;
    m_status.currentName.clear();
    publish(true);
    m_unstableBefore = std::exchange(m_unstableNow, {});

    const QStringList syncFolders = DesktopClient::syncFolders();
    std::vector<Work> work;
    bool unstable = false;
    for (const auto &source : m_settings.sources) {
        if (!source.enabled)
            continue;
        LocalFiles::WalkOptions options;
        options.sourceId = source.id;
        options.root = source.path;
        options.excludedRoots = m_excludedRoots;
        options.syncFolders = syncFolders;
        options.photos = m_settings.photos;
        options.videos = m_settings.videos;
        options.cancel = &m_cancelled;
        if (!QFileInfo(source.path).isDir())
            continue; // An unplugged drive: its rows stay as they are.
        const auto files = LocalFiles::walk(options);
        if (cancelled())
            return;
        const auto rows = m_ledger->entries(source.id);
        QSet<QString> present;
        for (const auto &file : files) {
            present.insert(file.relativePath);
            const auto it = rows.constFind(file.relativePath);
            if (auto w = evaluate(file, it == rows.constEnd() ? nullptr : &*it, source, &unstable))
                work.push_back(std::move(*w));
            if (cancelled())
                return;
        }
        m_ledger->removeMissing(source.id, present);
    }
    Q_EMIT ledgerChanged();

    // Failed files wait for their back-off unless the user asked.
    const double t = now();
    auto isPrioritized = [this](const Work &w) { return m_prioritized.contains(w.entry.sourceId + u'\n' + w.entry.relativePath); };
    std::erase_if(work, [&](const Work &w) {
        return !force && !isPrioritized(w) && w.entry.state == LedgerState::Failed &&
               t - w.entry.updatedAt < retryDelay(w.entry.attempts);
    });

    try {
        hashLayer(work);
        // Oldest first; what the user asked for with "Back Up Now" on a selection before everything else.
        std::sort(work.begin(), work.end(), [&](const Work &a, const Work &b) {
            const bool pa = isPrioritized(a), pb = isPrioritized(b);
            if (pa != pb)
                return pa;
            return a.entry.captureTime.value_or(a.entry.mtime) < b.entry.captureTime.value_or(b.entry.mtime);
        });
        const bool firstRun = !m_settings.firstRunConfirmed;
        m_status.total = int(work.size());
        m_status.done = 0;
        m_reservedNames.clear();
        m_claimed.clear();
        for (size_t from = 0; from < work.size(); from += batchSize) {
            std::vector<Work *> batch;
            for (size_t i = from; i < std::min(work.size(), from + batchSize); ++i)
                batch.push_back(&work[i]);
            m_status.phase = BackupStatus::Phase::Reconciling;
            m_status.done = int(from);
            publish(true);
            reconcile(batch, force);
            if (cancelled() || m_nextSettings)
                return;
            refreshCounts();
            Q_EMIT ledgerChanged();
            if (firstRun)
                continue;
            for (Work *w : batch) {
                if (w->entry.isDone()) {
                    ++m_status.done;
                    continue;
                }
                if (m_nextSettings) {
                    // New settings (another folder or naming, backup turned off): not one more file with the old ones.
                    refreshCounts();
                    Q_EMIT ledgerChanged();
                    return;
                }
                if (upload(*w, m_settings.folder) == Outcome::Stop) {
                    refreshCounts();
                    publish(true);
                    Q_EMIT ledgerChanged();
                    return;
                }
                ++m_status.done;
            }
        }
        refreshCounts();
        if (firstRun) {
            m_status.phase = BackupStatus::Phase::AwaitingConfirmation;
            m_status.alreadyOnServer = m_status.counts.matched - m_status.counts.desktopClient + m_status.counts.uploaded;
            m_status.willUpload = m_status.counts.pending + m_status.counts.failed;
            if (m_status.willUpload == 0) {
                // Nothing to confirm.
                m_status.phase = BackupStatus::Phase::UpToDate;
            }
            publish(true);
            Q_EMIT ledgerChanged();
            return;
        }
    } catch (const NetworkError &error) {
        Work none;
        handleError(none, error);
        refreshCounts();
        publish(true);
        return;
    }
    finishPass();
    m_unstablePasses = unstable ? m_unstablePasses + 1 : 0;
    if (unstable) {
        // Files still being written: the model starts another pass after the stability time — a limited number of
        // times in a row; after that the folder watcher and the periodic pass look again.
        m_status.message = tr("Waiting for files that are still being copied.");
        m_status.retryIn = m_unstablePasses <= maxUnstableRetries ? int(LocalFiles::stableSeconds) + 2 : 0;
        publish(true);
    }
}

void BackupEngine::finishPass()
{
    m_prioritized.clear(); // a pass went through: the request is done
    refreshCounts();
    m_status.lastRun = now();
    m_status.currentName.clear();
    m_status.currentPath.clear();
    const int waiting = m_status.counts.pending + m_status.counts.failed;
    m_status.phase = m_status.counts.failed > 0 ? BackupStatus::Phase::Incomplete
                     : waiting > 0              ? BackupStatus::Phase::Idle
                                                : BackupStatus::Phase::UpToDate;
    publish(true);
    Q_EMIT ledgerChanged();
}

BackupEngine::Outcome BackupEngine::upload(Work &work, const QString &folderBase)
{
    // An import the user started goes on through their pause; the pause itself stays as `setPaused` left it.
    if (m_paused.load() && !m_userImport) {
        QMutexLocker lock(&m_mutex);
        m_status.phase = BackupStatus::Phase::Paused;
        m_status.message = m_pauseReason;
        return Outcome::Stop;
    }
    if (cancelled())
        return Outcome::Stop;
    LedgerEntry &entry = work.entry;
    // The file must still be the one that was hashed.
    const QFileInfo info(work.absolutePath);
    if (!info.exists() || info.size() != entry.size ||
        std::abs(double(info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()) / 1000.0 - entry.mtime) > 0.001)
        return Outcome::Continue;

    const double captured = entry.captureTime.value_or(entry.mtime);
    const QString folder = BackupNaming::folder(folderBase, m_settings.subfolders, captured);
    const QString ext = BackupMatcher::extension(entry.name());
    const QString name =
        BackupNaming::fileName(entry.name(), ext.isEmpty() ? u"bin"_s : ext, entry.kind == MediaKind::Video, captured,
                               m_settings.naming, BackupNaming::stableCounter(entry.sha256));
    m_status.phase = BackupStatus::Phase::Uploading;
    m_status.currentName = entry.name();
    m_status.currentPath = work.absolutePath;
    m_status.currentSent = 0;
    m_status.currentSize = entry.size;
    publish(true);

    try {
        const auto result = uploadFile(work.absolutePath, folder, name, entry.size, captured, entry.sha256,
                                       [this](qint64 sent, qint64 total) {
                                           m_status.currentSent = sent;
                                           m_status.currentSize = total;
                                           publish();
                                       });
        entry.state = result.alreadyThere ? LedgerState::Matched : LedgerState::Uploaded;
        // Found at the destination: by content when the server lists this file's checksum, else by name and size only.
        entry.matchedBy = !result.alreadyThere             ? std::nullopt
                          : result.hasSha256(entry.sha256) ? std::optional(MatchReason::ServerHash)
                                                           : std::optional(MatchReason::ServerDestination);
        entry.serverPath = result.path;
        entry.serverFileId = result.fileId > 0 ? std::optional(result.fileId) : std::nullopt;
        entry.serverEtag = result.etag;
        entry.attempts = 0;
        entry.lastError.clear();
        entry.updatedAt = now();
        m_ledger->upsert(entry);
        m_prioritized.remove(entry.sourceId + u'\n' + entry.relativePath);
        if (!result.alreadyThere) {
            ++m_status.uploadedThisPass;
            if (result.fileId > 0) {
                indexUploaded(result.fileId);
                Q_EMIT uploaded(result.fileId, result.path);
            }
        }
        // Sidecars next to the photo, named like it (SPEC §7.17.1, "Upload sidecar files").
        if (m_settings.uploadSidecars) {
            const QString uploadedBase = BackupMatcher::baseName(result.path.section(u'/', -1));
            for (const auto &sidecar : work.sidecars) {
                const QFileInfo sidecarInfo(sidecar);
                try {
                    uploadFile(sidecar, folder, uploadedBase + u'.' + sidecarInfo.suffix().toLower(), sidecarInfo.size(),
                               captured, LocalFiles::sha256(sidecar, &m_cancelled), {});
                } catch (const NetworkError &error) {
                    qCInfo(lcBackup) << "sidecar upload failed:" << error.description();
                }
            }
        }
        refreshCounts();
        publish();
        return Outcome::Continue;
    } catch (const NetworkError &error) {
        return handleError(work, error);
    }
}

net::UploadedFile BackupEngine::uploadFile(const QString &localPath, const QString &folder, const QString &fileName,
                                           qint64 size, double captureTime, const QString &sha256,
                                           const net::Uploader::Progress &progress)
{
    if (!m_createdFolders.contains(folder)) {
        m_uploader->ensureFolder(folder);
        m_createdFolders.insert(folder);
    }
    return uploadChecked(*m_uploader, localPath, folder, fileName, size, captureTime, sha256, m_reservedNames[folder], progress);
}

net::UploadedFile BackupEngine::uploadChecked(const net::Uploader &uploader, const QString &localPath, const QString &folder,
                                              const QString &fileName, qint64 size, double captureTime,
                                              const QString &sha256, QSet<QString> &reserved,
                                              const net::Uploader::Progress &progress)
{
    // Layer 5 (SPEC §7.17.4): the destination's name. Same size → this file is there already (not uploaded again; the
    // caller tells a content match — the server's checksum — from a name and size match); different → the next free
    // "name (n).ext". Names other uploads of this pass took are skipped. Never overwritten: `uploadTo` refuses a name
    // that was taken since (412), and the next pass looks again.
    QString name = fileName;
    for (int n = 2;; ++n) {
        if (!reserved.contains(name)) {
            const auto existing = uploader.stat(net::Uploader::joinPath(folder, name));
            if (!existing)
                break;
            qCDebug(lcBackup) << "destination taken:" << name << existing->size << existing->fileId << "local size" << size;
            if (existing->size == size && existing->fileId > 0) {
                net::UploadedFile found = *existing;
                found.alreadyThere = true;
                reserved.insert(name);
                return found;
            }
        }
        if (n > 999)
            throw NetworkError(NetworkError::Kind::Conflict, u"No free file name"_s, 409);
        name = BackupNaming::conflictName(fileName, n);
    }
    net::Uploader::Options options;
    options.modifiedAt = qint64(std::floor(captureTime)); // the capture time, as the Apple app does
    options.sha256 = sha256;
    reserved.insert(name);
    qCDebug(lcBackup) << "uploading" << localPath << "as" << name;
    return uploader.uploadTo(localPath, net::Uploader::joinPath(folder, name), options, progress);
}

BackupEngine::Outcome BackupEngine::handleError(Work &work, const std::exception &exception)
{
    const auto *error = dynamic_cast<const NetworkError *>(&exception);
    const auto kind = error ? error->kind() : NetworkError::Kind::Transport;
    const QString description = error ? error->description() : QString::fromUtf8(exception.what());
    auto stopWith = [&](const QString &blocker) {
        m_status.phase = BackupStatus::Phase::Failed;
        m_status.blocker = blocker;
        m_status.message = description;
        return Outcome::Stop;
    };
    auto failFile = [&] {
        if (work.entry.relativePath.isEmpty())
            return;
        work.entry.state = LedgerState::Failed;
        ++work.entry.attempts;
        work.entry.lastError = description;
        work.entry.updatedAt = now();
        m_ledger->upsert(work.entry);
    };
    auto waitForServer = [&] {
        // The whole pass waits; the model starts the next one on a network change or after `retryIn` — as long as the
        // server asked for (Retry-After), within reason.
        m_status.phase = BackupStatus::Phase::Paused;
        m_status.message = tr("Waiting for the server: %1").arg(description);
        const int asked = error ? error->retryAfter : 0;
        m_status.retryIn = asked > 0 ? std::clamp(asked, 5, 3600) : 120;
        return Outcome::Stop;
    };
    switch (kind) {
    case NetworkError::Kind::Cancelled:
        m_status.phase = BackupStatus::Phase::Idle;
        return Outcome::Stop;
    case NetworkError::Kind::Unauthorized:
        Q_EMIT unauthorized();
        return stopWith(u"unauthorized"_s);
    case NetworkError::Kind::InsufficientStorage: return stopWith(u"insufficientStorage"_s);
    case NetworkError::Kind::Forbidden: return stopWith(u"forbidden"_s);
    case NetworkError::Kind::UntrustedCertificate:
    case NetworkError::Kind::ClientCertificateRequired: return stopWith(u"serverTrust"_s);
    case NetworkError::Kind::Offline:
    case NetworkError::Kind::TimedOut:
    case NetworkError::Kind::Transport:
    case NetworkError::Kind::Maintenance:
        return waitForServer();
    default:
        break;
    }
    if (error && (error->isTransient() || kind == NetworkError::Kind::InvalidResponse)) {
        // 429, 423, 5xx, an answer that makes no sense: the server is not well, and the next file would fail the same
        // way. The pass waits instead of marking the whole list failed. This file is marked, so that a file the server
        // fails on every time is passed by (its back-off) and does not hold up the others for good; being asked to
        // slow down (429) is not about the file.
        if (kind != NetworkError::Kind::RateLimited)
            failFile();
        return waitForServer();
    }
    if (work.entry.relativePath.isEmpty()) {
        // Not about one file (the reconciliation's search): this pass cannot go on, and says so.
        qCInfo(lcBackup) << "pass failed:" << description;
        m_status.phase = BackupStatus::Phase::Failed;
        m_status.message = description;
        return Outcome::Stop;
    }
    // A problem with this file (also one that cannot be read on this computer): try it again after its back-off, and
    // go on with the next.
    failFile();
    qCInfo(lcBackup) << "upload failed:" << description;
    return Outcome::Continue;
}

void BackupEngine::indexUploaded(FileId fileId)
{
    // The new file appears in the timeline before the next sync (Apple §7.18.6), when it lies in the timeline folders.
    try {
        const auto items = m_remote->api().items({fileId}, dav::prop::mediaIndex());
        std::vector<MediaItem> visible;
        for (const auto &item : items) {
            const auto &folders = m_features.userConfig.photosSourceFolders;
            if (std::any_of(folders.begin(), folders.end(), [&](const QString &f) {
                    return f == u"/" || item.path.startsWith(f.endsWith(u'/') ? f : f + u'/');
                }))
                visible.push_back(item);
        }
        if (!visible.empty())
            m_store->upsert(visible);
    } catch (const std::exception &) {
        // The next sync picks it up.
    }
}

void BackupEngine::importFiles(const ImportRequest &request)
{
    if (deferWhileBusy([this, request] { importFiles(request); }))
        return;
    m_busy = true;
    ImportResult result;
    result.deviceId = request.deviceId;
    try {
        importNow(request, result);
        refreshCounts();
    } catch (const store::SqlError &error) {
        // The app's own database (a full disk, a locked file): the import ends here and says so.
        qCWarning(lcBackup) << "backup database error during an import:" << error.message();
        result.error = tr("The import could not save its progress on this computer. Check that the disk is not full.");
    }
    Q_EMIT ledgerChanged();
    Q_EMIT importFinished(result);
    m_busy = false;
    takeWaiting();
    runDeferred();
}

void BackupEngine::importNow(const ImportRequest &request, ImportResult &result)
{
    open();
    if (request.mtpFiles.empty()) {
        importBatch(request, result);
    } else {
        // capture: a camera or phone over MTP/PTP (SPEC §7.18): files are copied to the staging folder a batch at a
        // time, uploaded from there and removed again, so the cache never holds more than one batch.
        auto *mtp = MtpBackend::instance();
        constexpr size_t batch = 25;
        // The names come from the device: each one is made safe, and the result must lie below the staging folder
        // before anything is created, written or removed (no `..`, separators or links out of it).
        QDir().mkpath(request.root);
        // Also when the import ends on an error.
        const auto removeStaging = qScopeGuard([&request] { QDir(request.root).removeRecursively(); });
        for (size_t from = 0; from < request.mtpFiles.size() && !cancelled(); from += batch) {
            ImportRequest part = request;
            part.relativePaths.clear();
            part.mtpFiles.clear();
            part.localPaths.clear();
            part.deleteAfterUpload = false; // deleting on the device is not offered for MTP/PTP
            QStringList staged;
            QSet<QString> used;
            for (size_t i = from; i < std::min(request.mtpFiles.size(), from + batch) && !cancelled(); ++i) {
                const auto &file = request.mtpFiles[i];
                Q_EMIT importProgress(request.deviceId, int(i), int(request.mtpFiles.size()), file.path.section(u'/', -1));
                const QString relative = MtpBackend::safeRelativePath(file.path);
                QString local = relative.isEmpty() ? QString() : QDir(request.root).filePath(relative);
                // Two device paths that come out as one local name ("a:b" and "a_b", or names that differ in case only
                // on a case-insensitive disk) get their own files.
                for (int n = 2; !local.isEmpty() && used.contains(local.toLower()); ++n) {
                    const qsizetype slash = relative.lastIndexOf(u'/');
                    local = QDir(request.root)
                                .filePath(relative.left(slash + 1) +
                                          net::Uploader::numberedName(relative.mid(slash + 1), n));
                }
                if (local.isEmpty() || part.localPaths.contains(file.path) ||
                    !MtpBackend::isInside(request.root, local)) {
                    qCWarning(lcBackup) << "unsafe device path skipped:" << file.path;
                    ++result.failed;
                    continue;
                }
                const QString folder = QFileInfo(local).absolutePath();
                if (!QDir().mkpath(folder) || !MtpBackend::isInside(request.root, local) || !mtp ||
                    !mtp->download(request.mtpDevice, file, local, &m_cancelled)) {
                    ++result.failed;
                    continue;
                }
                used.insert(local.toLower());
                staged.append(local);
                part.relativePaths.append(file.path);
                part.localPaths.insert(file.path, local);
            }
            const auto removeStaged = qScopeGuard([&staged] {
                for (const auto &local : staged)
                    QFile::remove(local);
            });
            if (!part.relativePaths.isEmpty() && !importBatch(part, result))
                break;
        }
    }
}

bool BackupEngine::importBatch(const ImportRequest &request, ImportResult &result)
{
    const QString sourceId = deviceSourceId(request.deviceId);
    BackupSource source;
    source.id = sourceId;
    source.path = request.root;
    source.allowOnlineOnly = true;
    std::vector<Work> work;
    const auto rows = m_ledger->entries(sourceId);
    int index = 0;
    for (const auto &relative : request.relativePaths) {
        if (cancelled())
            return false;
        const QString absolute = request.localPaths.value(relative, QDir(request.root).filePath(relative));
        const QFileInfo info(absolute);
        const auto kind = LocalFiles::kindOf(info.fileName());
        if (!info.isFile() || !kind)
            continue;
        Q_EMIT importProgress(request.deviceId, index++, int(request.relativePaths.size()), info.fileName());
        LocalFile file;
        file.sourceId = sourceId;
        file.relativePath = relative;
        file.absolutePath = absolute;
        file.size = info.size();
        // Cards are written once; the stability check is not needed for them.
        file.mtime = double(info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()) / 1000.0;
        file.kind = *kind;
        const auto it = rows.constFind(relative);
        bool unstable = false;
        std::optional<Work> w;
        {
            // No date limit for an import, and what failed before is tried again at once (the user asked). Put back
            // also when the ledger throws.
            const BackupSettings saved = m_settings;
            m_settings.since.reset();
            m_retryAll = true;
            const auto restore = qScopeGuard([this, &saved] {
                m_settings = saved;
                m_retryAll = false;
            });
            // Cards are written once (and camera clocks put times in the future): no stability wait.
            w = evaluate(file, it == rows.constEnd() ? nullptr : &*it, source, &unstable, false);
        }
        if (w)
            work.push_back(std::move(*w));
        else if (auto row = m_ledger->entry(sourceId, relative); row && row->isDone())
            ++result.alreadyThere;
    }
    try {
        hashLayer(work);
        m_claimed.clear();
        for (size_t from = 0; from < work.size(); from += batchSize) {
            std::vector<Work *> batch;
            for (size_t i = from; i < std::min(work.size(), from + batchSize); ++i)
                batch.push_back(&work[i]);
            reconcile(batch, true);
        }
    } catch (const NetworkError &error) {
        result.error = error.description();
        return false;
    }
    // Album (optional), created when missing.
    std::optional<Album> album;
    if (!request.albumName.trimmed().isEmpty()) {
        try {
            const auto albums = m_remote->api().listAlbums(AlbumKind::Own, false);
            for (const auto &a : albums) {
                if (a.name == request.albumName.trimmed() || a.title == request.albumName.trimmed())
                    album = a;
            }
            if (!album) {
                m_remote->api().createAlbum(request.albumName.trimmed());
                Album created;
                created.kind = AlbumKind::Own;
                created.name = request.albumName.trimmed();
                created.title = created.name;
                album = created;
            }
        } catch (const NetworkError &error) {
            qCInfo(lcBackup) << "album not available:" << error.description();
        }
    }
    const QString folder = request.folder.isEmpty() ? m_settings.folder : request.folder;
    m_reservedNames.clear();
    m_createdFolders.clear();
    // The user started this import: it is not held by the backup's pause (which `setPaused` alone changes).
    m_userImport = true;
    const auto endImport = qScopeGuard([this] { m_userImport = false; });
    int done = 0;
    for (auto &w : work) {
        Q_EMIT importProgress(request.deviceId, done++, int(work.size()), w.entry.name());
        if (!w.entry.isDone()) {
            const auto outcome = upload(w, folder);
            if (outcome == Outcome::Stop) {
                result.error = m_status.message;
                return false;
            }
        }
        if (w.entry.state == LedgerState::Uploaded)
            ++result.uploaded;
        else if (w.entry.isDone())
            ++result.alreadyThere;
        else
            ++result.failed;
        if (album && w.entry.isDone() && !w.entry.serverPath.isEmpty()) {
            try {
                m_remote->api().addToAlbum(*album, w.entry.serverPath);
            } catch (const NetworkError &) {
            }
        }
        // Delete from the device only when the server copy is verified by content: our own upload or a content
        // match, the card's file read again (still the hashed one), and the server listing this file with the same
        // size, file id and content (checksum, or still our upload's version). Matches by name, size, time or
        // destination and converted copies never qualify (SPEC-2026-11-27 §8.1.6, Apple §7.18.8). The file goes to the
        // trash; when that is not possible (no trash on the card) it stays and the summary says so — never deleted
        // outright.
        if (request.deleteAfterUpload && w.entry.isDone()) {
            bool verified = false;
            if (CaptureFreeUp::isVerifiable(w.entry)) {
                try {
                    verified = CaptureFreeUp::localUnchanged(w.entry, w.absolutePath, m_cancel) &&
                               CaptureFreeUp::verifyOnServer(w.entry, *m_uploader, m_remote.get());
                } catch (const NetworkError &) {
                }
            }
            if (!verified)
                ++result.keptUnverified;
            else if (m_moveToTrash ? m_moveToTrash(w.absolutePath) : QFile::moveToTrash(w.absolutePath))
                ++result.deleted;
            else
                ++result.trashFailed;
        }
    }
    return true;
}

} // namespace ncp::backup
