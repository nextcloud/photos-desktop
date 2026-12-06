// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SyncEngine.h"
#include "SyncFolderTree.h" // memory-perf
#include "net/SyncListing.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLoggingCategory>
#include <QTimer>

Q_LOGGING_CATEGORY(lcSync, "ncp.sync")

using namespace Qt::StringLiterals;

namespace ncp::store {

namespace p = dav::prop;
using net::NetworkError;

namespace Key {
const QString initialComplete = u"initialComplete"_s;
const QString initialCursor = u"initialCursor"_s;
const QString lastDeltaSync = u"lastDeltaSync"_s;
const QString lastReconcile = u"lastReconcile"_s;
const QString sourceFolders = u"sourceFolders"_s;
const QString reconcileOwed = u"reconcileOwed"_s;
const QString suspectedMassDelete = u"suspectedMassDelete"_s;
const QString reconcileWalk = u"reconcileWalk"_s;
const QString reconcileCursor = u"reconcileCursor"_s;
const QString reconcileChecked = u"reconcileChecked"_s;
const QString reconcileKnown = u"reconcileKnown"_s;
const QString recentUploadsChecked = u"recentUploadsChecked"_s;
const QString albumsFetched = u"albumsFetched"_s;
const QString placesFetched = u"placesFetched"_s;
QString rootETag(const QString &folder) { return u"rootETag:"_s + folder; }
} // namespace Key

static double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

SyncEngine::SyncEngine(QString databasePath, net::ServerConnection connection, ServerFeatures features)
    : m_databasePath(std::move(databasePath))
    , m_connection(std::move(connection))
    , m_features(std::move(features))
    , m_cancel(std::make_shared<net::CancelToken>())
{
    qRegisterMetaType<SyncStatus>();
    qRegisterMetaType<ServerFeatures>();
}

SyncEngine::~SyncEngine() = default;

void SyncEngine::cancel()
{
    m_cancel->cancel();
}

AccountStore &SyncEngine::store()
{
    // Opened lazily on the engine's thread.
    if (!m_store)
        m_store = std::make_unique<AccountStore>(m_databasePath);
    return *m_store;
}

std::unique_ptr<net::PhotosApi> SyncEngine::api()
{
    return std::make_unique<net::PhotosApi>(m_connection, m_cancel);
}

void SyncEngine::updateFeatures(const ServerFeatures &features)
{
    m_features = features;
}

void SyncEngine::publish(SyncStatus::State state, int count, const QString &message)
{
    m_status.state = state;
    m_status.itemsFetched = count;
    m_status.message = message;
    // Also called from the handlers of database errors: reading the time of the last sync must not throw there (the
    // exception would leave the slot and end the app); the value known before stays.
    try {
        m_status.lastSync = store().syncDouble(Key::lastDeltaSync).value_or(0);
    } catch (const SqlError &error) {
        qCWarning(lcSync) << "database error:" << error.message();
    }
    Q_EMIT statusChanged(m_status);
}

QList<dav::QName> SyncEngine::indexProperties() const
{
    auto properties = p::mediaIndex();
    if (m_features.has(ServerFeature::PlaceCountry))
        properties.append(p::metadataPlaceCountry);
    if (m_features.has(ServerFeature::Captions))
        properties.append(p::metadataCaption);
    if (m_features.has(ServerFeature::MediaDuration))
        properties.append(p::metadataDuration);
    return properties;
}

QStringList SyncEngine::mimeTypes() const
{
    QStringList types = m_features.allMimeTypes();
    for (const auto &extra : MimeTypes::extras()) {
        if (!types.contains(extra))
            types.append(extra);
    }
    // The server's SEARCH accepts at most 100 operators; keep the MIME `or` small.
    while (types.size() > 15)
        types.removeLast();
    return types;
}

QStringList SyncEngine::scopes() const
{
    QStringList folders = m_features.userConfig.photosSourceFolders;
    if (!folders.contains(u"/"_s) && !folders.contains(u"/.archive"_s))
        folders.append(u"/.archive"_s);
    return folders;
}

bool SyncEngine::excludedByNomedia(const QString &path) const
{
    for (const auto &folder : m_features.nomediaPaths) {
        const QString prefix = folder == u"/" ? folder : folder + u'/';
        if (path.startsWith(prefix))
            return true;
    }
    return false;
}

QSet<FileId> SyncEngine::pendingFileIds()
{
    QSet<FileId> ids;
    auto statement = store().db().prepare(u"SELECT DISTINCT fileId FROM operation WHERE fileId IS NOT NULL AND state = 'pending'"_s);
    while (statement.step())
        ids.insert(statement.int64(0));
    return ids;
}

void SyncEngine::upsertFromServer(const std::vector<MediaItem> &items)
{
    if (items.empty())
        return;
    std::vector<MediaItem> wanted;
    wanted.reserve(items.size());
    for (const auto &item : items) {
        if (!excludedByNomedia(item.path))
            wanted.push_back(item);
    }
    // Server state wins, except for files with operations still in the outbox (SPEC §5.4.4).
    store().upsert(wanted, pendingFileIds());
    // What the server just listed exists: a running reconciliation walk need not look for it any more.
    if (store().syncValue(Key::reconcileWalk)) {
        QList<FileId> ids;
        for (const auto &item : items)
            ids.append(item.fileId);
        for (qsizetype start = 0; start < ids.size(); start += 500)
            store().db().exec(u"DELETE FROM reconcileUnseen WHERE fileId IN ("_s + idList(ids.mid(start, 500)) + u')');
    }
}

void SyncEngine::handleError(const NetworkError &error)
{
    switch (error.kind()) {
    case NetworkError::Kind::Offline:
    case NetworkError::Kind::TimedOut:
        publish(SyncStatus::State::Offline);
        break;
    case NetworkError::Kind::Cancelled:
        publish(SyncStatus::State::Idle);
        break;
    case NetworkError::Kind::Unauthorized:
        publish(SyncStatus::State::Unauthorized, 0, error.description());
        Q_EMIT unauthorized();
        break;
    default:
        qCWarning(lcSync) << "sync failed:" << error.description();
        publish(SyncStatus::State::Failed, 0, error.description());
    }
}

void SyncEngine::sync(int reconcile)
{
    m_requested = std::max(m_requested, reconcile);
    if (m_running)
        return; // the running sync picks the request up when it ends (it is re-entered from its event loop)
    m_running = true;
    m_cancel->reset();
    while (m_requested >= 0) {
        const auto request = Reconcile(m_requested);
        m_requested = -1;
        performSync(request);
        if (m_cancel->isCancelled())
            break;
    }
    m_running = false;
}

void SyncEngine::performSync(Reconcile request)
{
    try {
        const QString folderKey = m_features.userConfig.photosSourceFolders.join(u'|');
        if (store().syncValue(Key::sourceFolders) != folderKey) {
            // Timeline folders changed: rebuild the index (albums stay).
            store().deleteIndex();
            store().setSyncValue(Key::sourceFolders, folderKey);
        }
        // Root ETags are read once, before anything is fetched: a change during the fetch shows up next time.
        const auto roots = existingRoots(scopes());
        QStringList folders;
        for (const auto &root : roots)
            folders.append(root.folder);
        QList<Root> changedRoots;
        if (store().syncValue(Key::initialComplete) != u"1"_s) {
            initialSync(roots);
        } else {
            publish(SyncStatus::State::Syncing);
            changedRoots = incrementalSync(roots);
        }
        const bool owed = !changedRoots.isEmpty() || store().syncValue(Key::reconcileOwed) == u"1"_s;
        // memory-perf: a walk a change owes lists only the folders whose ETag changed (Apple §22.4.2).
        SyncFolderTree tree(store());
        const QString walkKey = folders.join(u'|');
        const auto walk = SyncFolderTree::choose(int(request), owed, tree.state(walkKey), now(), massDeleteConfirmationDelay);
        if (reconcileDue(request, owed, walk == SyncFolderTree::Walk::Targeted)) {
            if (walk == SyncFolderTree::Walk::Targeted) {
                const bool incomplete = targetedReconcile(roots);
                store().setSyncValue(Key::reconcileOwed, incomplete ? std::optional(u"1"_s) : std::nullopt);
                // Favourites change no ETag: checked as after a sync without a walk.
                syncFavorites(folders);
            } else {
                reconcile(folders, roots);
                store().setSyncValue(Key::reconcileOwed, std::nullopt);
            }
        } else {
            if (owed)
                store().setSyncValue(Key::reconcileOwed, u"1"_s);
            // Favourites change no ETag; without a reconciliation they need their own (cheap) check.
            syncFavorites(folders);
        }
        storeRootETags(changedRoots);
        publish(SyncStatus::State::Idle);
    } catch (const NetworkError &error) {
        handleError(error);
    } catch (const SqlError &error) {
        qCWarning(lcSync) << "database error:" << error.message();
        publish(SyncStatus::State::Failed, 0, error.message());
    }
}

QList<SyncEngine::Root> SyncEngine::existingRoots(const QStringList &folders)
{
    QList<Root> result;
    const auto photos = api();
    for (const auto &folder : folders) {
        if (m_cancel->isCancelled())
            throw NetworkError(NetworkError::Kind::Cancelled);
        try {
            result.append({folder, photos->folderETag(folder)});
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::NotFound)
                throw;
            // A missing folder makes the whole SEARCH fail with 404; the upload folder is created.
            if (folder == m_features.userConfig.photosLocation) {
                try {
                    photos->dav().mkcolRecursive(folder);
                    result.append({folder, QString()});
                } catch (const NetworkError &) {
                }
            }
        }
    }
    return result;
}

void SyncEngine::storeRootETags(const QList<Root> &roots)
{
    for (const auto &root : roots)
        store().setSyncValue(Key::rootETag(root.folder), root.etag.isEmpty() ? std::nullopt : std::optional(root.etag));
}

void SyncEngine::initialSync(const QList<Root> &roots)
{
    const double started = now();
    QStringList folders;
    for (const auto &root : roots)
        folders.append(root.folder);
    auto cursor = store().syncDouble(Key::initialCursor);
    int fetched = store().count();
    publish(SyncStatus::State::InitialSync, fetched);
    const auto photos = api();
    while (!folders.isEmpty()) {
        if (m_cancel->isCancelled())
            throw NetworkError(NetworkError::Kind::Cancelled);
        const auto page = photos->indexPage(folders, mimeTypes(), indexProperties(),
                                            net::PhotosApi::IndexOrder::CaptureTime, cursor);
        upsertFromServer(page.items);
        fetched += int(page.items.size());
        publish(SyncStatus::State::InitialSync, fetched);
        if (!page.next)
            break;
        cursor = page.next;
        store().setSyncValue(Key::initialCursor, QString::number(*page.next, 'f', 0));
        // Let queued slots (status requests, cancellation) run between pages.
        QCoreApplication::processEvents();
    }
    storeRootETags(roots);
    store().setSyncValue(Key::initialComplete, u"1"_s);
    store().setSyncValue(Key::initialCursor, std::nullopt);
    store().setSyncValue(Key::lastDeltaSync, QString::number(started, 'f', 3));
    // Items without a capture time are not reachable by capture-time paging; reconcile soon.
    store().setSyncValue(Key::lastReconcile, u"0"_s);
    store().setSyncValue(Key::reconcileOwed, u"1"_s);
}

QList<SyncEngine::Root> SyncEngine::incrementalSync(const QList<Root> &roots)
{
    const double started = now();
    QList<Root> changed;
    for (const auto &root : roots) {
        const auto stored = store().syncValue(Key::rootETag(root.folder));
        if (root.etag.isEmpty() || !stored || *stored != root.etag)
            changed.append(root);
    }
    const auto photos = api();
    if (!changed.isEmpty()) {
        const double last = store().syncDouble(Key::lastDeltaSync).value_or(0);
        QStringList folders;
        for (const auto &root : changed)
            folders.append(root.folder);
        const auto items = photos->changedItems(std::max(0.0, last - 600), folders, mimeTypes(), indexProperties(),
                                                searchLimit);
        upsertFromServer(items);
        if (int(items.size()) >= searchLimit)
            store().setSyncValue(Key::reconcileOwed, u"1"_s);
    }
    // Metadata the server fills in later (place, caption) changes no ETag: look at recent uploads again, a few times.
    const double t = now();
    const auto checked = store().syncDouble(Key::recentUploadsChecked);
    if (!checked || t - *checked >= 600 || t < *checked) {
        QList<FileId> recent;
        QString reached;
        QList<SqlValue> args{t - 48 * 3600};
        if (checked && t >= *checked) {
            QStringList ranges;
            for (const double checkpoint : {600.0, 3600.0, 6 * 3600.0, 24 * 3600.0, 47 * 3600.0}) {
                ranges << u"(uploadedAt > ? AND uploadedAt <= ?)"_s;
                args << *checked - checkpoint << t - checkpoint;
            }
            reached = u" AND ("_s + ranges.join(u" OR "_s) + u')';
        }
        auto statement = store().db().prepare(u"SELECT fileId FROM media WHERE uploadedAt > ? AND place IS NULL"_s +
                                              reached + u" ORDER BY uploadedAt DESC LIMIT 500"_s);
        statement.bindAll(args);
        while (statement.step())
            recent.append(statement.int64(0));
        if (!recent.isEmpty())
            upsertFromServer(photos->items(recent, indexProperties()));
        store().setSyncValue(Key::recentUploadsChecked, QString::number(t, 'f', 3));
    }
    store().setSyncValue(Key::lastDeltaSync, QString::number(started, 'f', 3));
    return changed;
}

void SyncEngine::syncFavorites(const QStringList &folders)
{
    if (folders.isEmpty())
        return;
    int answered = 0;
    const auto remote = api()->favoriteIds(folders, mimeTypes(), searchLimit, &answered);
    // A full answer may lack favourites: then none is taken away here (the next walk compares every flag).
    const bool complete = answered < searchLimit;
    const auto local = store().favoriteIds();
    const auto pending = pendingFileIds();
    QList<FileId> add, remove;
    for (const auto id : remote) {
        if (!local.contains(id) && !pending.contains(id))
            add.append(id);
    }
    if (complete) {
        for (const auto id : local) {
            if (!remote.contains(id) && !pending.contains(id))
                remove.append(id);
        }
    }
    store().db().transaction([&] {
        store().setFavorite(add, true);
        store().setFavorite(remove, false);
    });
}

bool SyncEngine::reconcileDue(Reconcile request, bool owed, bool targeted)
{
    const double t = now();
    const double sinceReconcile = t - store().syncDouble(Key::lastReconcile).value_or(0);
    const bool walking = store().syncValue(Key::reconcileWalk).has_value();
    const auto suspected = store().syncDouble(Key::suspectedMassDelete);
    const bool confirming = suspected && t - *suspected >= massDeleteConfirmationDelay;
    const bool overdue = sinceReconcile > 24 * 3600;
    switch (request) {
    case Reconcile::Now:
        return true;
    case Reconcile::Refresh:
        return walking || confirming || overdue || owed || sinceReconcile >= reconcileInterval;
    case Reconcile::Opened:
        return walking || confirming || overdue || owed;
    case Reconcile::IfDue: {
        // A walk costs about one request per thousand items: a large library is walked less often. memory-perf: a
        // targeted walk costs what changed, so the plain interval.
        const double interval = targeted ? reconcileInterval : std::max(reconcileInterval, double(store().count()) * 0.024);
        return walking || confirming || overdue || (owed && sinceReconcile >= interval);
    }
    }
    return false;
}

void SyncEngine::reconcile(const QStringList &folders, const QList<Root> &roots)
{
    const QString walk = folders.join(u'|');
    std::optional<double> cursor;
    bool finished = false;
    int checked = 0;
    if (store().syncValue(Key::reconcileWalk) == walk) {
        const auto stored = store().syncValue(Key::reconcileCursor);
        finished = stored == u"end"_s;
        if (stored && !finished)
            cursor = stored->toDouble();
        checked = store().syncValue(Key::reconcileChecked).value_or(u"0"_s).toInt();
        qCInfo(lcSync) << "reconcile: resuming after" << checked << "items";
    } else {
        // A new walk: every row of the index is unseen.
        store().db().transaction([&] {
            store().db().exec(u"DELETE FROM reconcileUnseen"_s);
            store().db().exec(u"INSERT INTO reconcileUnseen(fileId) SELECT fileId FROM media"_s);
            const int known = store().db().changes();
            store().setSyncValue(Key::reconcileWalk, walk);
            store().setSyncValue(Key::reconcileCursor, std::nullopt);
            store().setSyncValue(Key::reconcileChecked, u"0"_s);
            store().setSyncValue(Key::reconcileKnown, QString::number(known));
        });
        // memory-perf: the folder tree as this walk begins; it becomes the targeted walks' tree when the walk is through.
        snapshotFolders(roots, walk);
    }
    publish(SyncStatus::State::Reconciling, checked);
    const bool compareCaptions = m_features.has(ServerFeature::Captions);
    auto properties = p::mediaReconcile();
    properties << p::lastModified << p::contentType << p::metadataOriginalDateTime;
    if (compareCaptions)
        properties << p::metadataCaption;
    const auto photos = api();
    while (!finished && !folders.isEmpty()) {
        if (m_cancel->isCancelled())
            throw NetworkError(NetworkError::Kind::Cancelled);
        const auto page = photos->indexPage(folders, mimeTypes(), properties, net::PhotosApi::IndexOrder::Modified,
                                            cursor, 2000);
        // Read per page, after the page arrived: a walk of a large library takes minutes, and what the user changed
        // meanwhile (queued in the outbox) must not be overwritten with the server's older state.
        const auto pending = pendingFileIds();
        QList<FileId> ids;
        QSet<FileId> seen;
        std::vector<const MediaItem *> unique;
        for (const auto &item : page.items) {
            if (seen.contains(item.fileId) || excludedByNomedia(item.path))
                continue;
            seen.insert(item.fileId);
            ids.append(item.fileId);
            unique.push_back(&item);
        }
        const auto rows = store().reconcileRows(ids);
        QList<FileId> refetch;
        store().db().transaction([&] {
            for (const auto *item : unique) {
                if (pending.contains(item->fileId))
                    continue;
                const auto it = rows.constFind(item->fileId);
                if (it == rows.cend()) {
                    refetch.append(item->fileId);
                    continue;
                }
                if (it->path != item->path)
                    store().updatePath(item->fileId, item->path);
                const bool captionDiffers = compareCaptions && it->caption != item->caption;
                if (it->etag != item->etag || it->favorite != item->isFavorite || it->place != item->place ||
                    captionDiffers)
                    refetch.append(item->fileId);
            }
            for (qsizetype start = 0; start < ids.size(); start += 500)
                store().db().exec(u"DELETE FROM reconcileUnseen WHERE fileId IN ("_s + idList(ids.mid(start, 500)) + u')');
            checked += int(unique.size());
            store().setSyncValue(Key::reconcileChecked, QString::number(checked));
            store().setSyncValue(Key::reconcileCursor,
                                 page.next ? std::optional(QString::number(*page.next, 'f', 0)) : std::optional(u"end"_s));
        });
        if (!refetch.isEmpty())
            upsertFromServer(photos->items(refetch, indexProperties()));
        publish(SyncStatus::State::Reconciling, checked);
        if (!page.next)
            finished = true;
        else
            cursor = page.next;
        QCoreApplication::processEvents();
    }
    // What the walk never met is gone (or moved out of the timeline folders).
    QList<FileId> missing;
    {
        auto statement = store().db().prepare(u"SELECT fileId FROM reconcileUnseen"_s);
        while (statement.step())
            missing.append(statement.int64(0));
    }
    QList<FileId> removable;
    const auto pending = pendingFileIds();
    for (const auto id : missing) {
        if (!pending.contains(id))
            removable.append(id);
    }
    applyRemovals(removable, true);
    store().db().transaction([&] {
        store().db().exec(u"DELETE FROM reconcileUnseen"_s);
        store().setSyncValue(Key::reconcileWalk, std::nullopt);
        store().setSyncValue(Key::reconcileCursor, std::nullopt);
        store().setSyncValue(Key::lastReconcile, QString::number(now(), 'f', 3));
    });
    SyncFolderTree(store()).finishFullWalk(walk, now()); // memory-perf
}

// MARK: - Targeted walk (memory-perf, Apple §22.4.2)

void SyncEngine::snapshotFolders(const QList<Root> &roots, const QString &walk)
{
    std::vector<std::pair<QString, QString>> entries;
    try {
        const auto photos = api();
        for (const auto &root : roots) {
            if (m_cancel->isCancelled())
                throw NetworkError(NetworkError::Kind::Cancelled);
            // A root without an ETag is listed again by the first targeted walk.
            if (!root.etag.isEmpty())
                entries.emplace_back(root.folder, root.etag);
            for (const auto &folder : net::SyncListing::foldersBelow(photos->dav(), root.folder)) {
                if (!folder.etag.isEmpty())
                    entries.emplace_back(folder.path, folder.etag);
            }
        }
    } catch (const NetworkError &error) {
        using K = NetworkError::Kind;
        if (error.kind() == K::Offline || error.kind() == K::TimedOut || error.kind() == K::Cancelled ||
            error.kind() == K::Unauthorized)
            throw;
        qCInfo(lcSync) << "sync: no folder tree (" << error.description() << "); walks stay full ones";
        SyncFolderTree(store()).storeSnapshot(std::nullopt, walk);
        return;
    }
    SyncFolderTree(store()).storeSnapshot(entries, walk);
}

bool SyncEngine::targetedReconcile(const QList<Root> &roots)
{
    SyncFolderTree tree(store());
    QStringList folders;
    QList<std::pair<QString, QString>> rootETags;
    for (const auto &root : roots) {
        folders.append(root.folder);
        rootETags.append({root.folder, root.etag});
    }
    tree.beginTargeted(rootETags, folders.join(u'|'));
    publish(SyncStatus::State::Reconciling, 0);
    const auto photos = api();
    const QStringList types = mimeTypes();
    int listed = 0;
    int checked = 0;
    int refreshed = 0;
    while (const auto path = tree.nextQueued()) {
        if (m_cancel->isCancelled())
            throw NetworkError(NetworkError::Kind::Cancelled);
        net::SyncFolderListing listing;
        try {
            listing = net::SyncListing::listFolder(photos->dav(), *path);
        } catch (const NetworkError &error) {
            using K = NetworkError::Kind;
            if (error.kind() == K::Offline || error.kind() == K::TimedOut || error.kind() == K::Cancelled ||
                error.kind() == K::Unauthorized)
                throw;
            if (error.kind() == K::NotFound) {
                // Gone since its parent was listed: everything below it is missing (unless another listing meets it).
                tree.folderGone(*path);
            } else {
                // Not available (an external storage that is not mounted answers 503): nothing below it is missing.
                qCInfo(lcSync) << "targeted walk: a folder was not listed:" << error.description();
                tree.folderUnavailable(*path);
            }
            continue;
        }
        // Files in excluded (.nomedia) folders are not in the index: not read again every time.
        std::erase_if(listing.children, [this](const net::SyncFolderEntry &entry) { return !entry.isFolder && excludedByNomedia(entry.path); });
        // Per folder, as in the full walk: operations queued while the walk runs are respected.
        const auto pending = pendingFileIds();
        // New files and files whose ETag or path differ (an edit, a rename, a move here): read by id, with everything the
        // index keeps, before the folder counts as done (a walk cut off here reads them again).
        const auto refresh = tree.filesToRefresh(listing, pending, types);
        for (qsizetype start = 0; start < refresh.size(); start += 200) {
            if (m_cancel->isCancelled())
                throw NetworkError(NetworkError::Kind::Cancelled);
            upsertFromServer(photos->items(refresh.mid(start, 200), indexProperties()));
        }
        tree.recordListing(*path, listing);
        ++listed;
        checked += int(listing.children.size());
        refreshed += int(refresh.size());
        publish(SyncStatus::State::Reconciling, checked);
        QCoreApplication::processEvents();
    }
    QList<FileId> removable;
    const auto pending = pendingFileIds();
    for (const auto id : tree.missing()) {
        if (!pending.contains(id))
            removable.append(id);
    }
    // Through the mass-delete guard; suspects this walk did not meet stay for the full walk to confirm.
    store().setSyncValue(Key::reconcileKnown, QString::number(store().count()));
    applyRemovals(removable, false);
    const bool incomplete = tree.finishTargeted(now());
    qCInfo(lcSync) << "targeted walk:" << listed << "folders listed," << checked << "entries," << removable.size()
                   << "missing," << refreshed << "refreshed" << (incomplete ? "(incomplete)" : "");
    return incomplete;
}

void SyncEngine::applyRemovals(const QList<FileId> &missing, bool complete)
{
    // memory-perf: a targeted walk (not complete) does not see every suspect: it keeps them for the full walk.
    if (missing.isEmpty() && !complete)
        return;
    if (missing.isEmpty()) {
        store().setSyncValue(Key::suspectedMassDelete, std::nullopt);
        store().db().exec(u"DELETE FROM reconcileSuspect"_s);
        return;
    }
    const int known = store().syncValue(Key::reconcileKnown).value_or(u"0"_s).toInt();
    // Items on mounted storage (shares, external storage, group folders) look gone when the storage is not mounted.
    bool mounted = false;
    for (qsizetype start = 0; start < missing.size() && !mounted; start += 500) {
        mounted = store()
                      .db()
                      .scalar(u"SELECT 1 FROM media WHERE mountType != '' AND fileId IN ("_s +
                              idList(missing.mid(start, 500)) + u") LIMIT 1"_s)
                      .has_value();
    }
    const bool massive = known > 20 && missing.size() * 2 > known;
    if (!massive && !mounted) {
        store().removeItems(missing);
        store().setSyncValue(Key::suspectedMassDelete, std::nullopt);
        store().db().exec(u"DELETE FROM reconcileSuspect"_s);
        return;
    }
    // Not applied at once: kept as suspects; a later listing removes the suspects it lacks too, an hour later at the
    // earliest, and only when a sample answers 404.
    const auto suspected = store().syncDouble(Key::suspectedMassDelete);
    if (!suspected) {
        store().db().transaction([&] {
            store().db().exec(u"DELETE FROM reconcileSuspect"_s);
            auto insert = store().db().prepare(u"INSERT OR IGNORE INTO reconcileSuspect(fileId) VALUES (?)"_s);
            for (const auto id : missing) {
                insert.reset();
                insert.bind(1, id);
                insert.run();
            }
            store().setSyncValue(Key::suspectedMassDelete, QString::number(now(), 'f', 0));
        });
        qCWarning(lcSync) << "reconcile: holding back removal of" << missing.size() << "items until confirmed";
        return;
    }
    if (now() - *suspected < massDeleteConfirmationDelay || !complete)
        return;
    QSet<FileId> missingSet(missing.begin(), missing.end());
    QList<FileId> confirmed;
    auto statement = store().db().prepare(u"SELECT fileId FROM reconcileSuspect"_s);
    while (statement.step()) {
        if (missingSet.contains(statement.int64(0)))
            confirmed.append(statement.int64(0));
    }
    // Sample: up to five of them must answer 404 by path.
    const auto sample = store().items(confirmed.mid(0, 5));
    const auto photos = api();
    for (const auto &item : sample) {
        try {
            photos->dav().propfind(m_connection.filesUrl(item.path), 0, {p::fileId});
            qCWarning(lcSync) << "reconcile: a suspect still exists; removal not applied";
            store().setSyncValue(Key::suspectedMassDelete, std::nullopt);
            return;
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::NotFound)
                return;
        }
    }
    store().removeItems(confirmed);
    store().setSyncValue(Key::suspectedMassDelete, std::nullopt);
    store().db().exec(u"DELETE FROM reconcileSuspect"_s);
}

// MARK: - Collections

void SyncEngine::refreshAlbums(bool force)
{
    if (!m_features.has(ServerFeature::PhotosDAV))
        return;
    try {
        const auto fetched = store().syncDouble(Key::albumsFetched);
        if (!force && fetched && now() - *fetched < 600)
            return;
        const bool extended = m_features.has(ServerFeature::AlbumCover) || m_features.has(ServerFeature::AlbumDescription);
        const auto photos = api();
        store().replaceAlbums(AlbumKind::Own, photos->listAlbums(AlbumKind::Own, extended));
        try {
            store().replaceAlbums(AlbumKind::Shared, photos->listAlbums(AlbumKind::Shared, extended));
        } catch (const NetworkError &error) {
            if (error.kind() != NetworkError::Kind::NotFound)
                throw;
        }
        store().setSyncValue(Key::albumsFetched, QString::number(now(), 'f', 0));
    } catch (const NetworkError &error) {
        if (error.kind() == NetworkError::Kind::Unauthorized)
            Q_EMIT unauthorized();
        else if (error.kind() != NetworkError::Kind::Cancelled)
            Q_EMIT collectionError(error.description());
    } catch (const SqlError &error) {
        Q_EMIT collectionError(error.message());
    }
}

void SyncEngine::refreshAlbumContent(const QString &albumId, bool force)
{
    try {
        const auto album = store().album(albumId);
        if (!album)
            return;
        const auto fetched = store().albumContentFetchedAt(albumId);
        if (!force && fetched && *fetched > 0 && now() - *fetched < 300)
            return;
        fetchAlbumContent(*album);
    } catch (const SqlError &error) {
        Q_EMIT collectionError(error.message());
    }
}

void SyncEngine::fetchAlbumContent(const Album &album)
{
    const QString albumId = album.id();
    try {
        std::vector<AccountStore::AlbumChild> children;
        for (auto &child : api()->albumContent(album))
            children.push_back({child.item, child.childName, child.origin, child.ownerPath});
        // Album operations still queued are applied on top by the outbox when it runs; do not overwrite while pending.
        const bool pending = store()
                                 .db()
                                 .scalar(u"SELECT 1 FROM operation WHERE kind IN ('albumAdd','albumRemove') AND "
                                         u"json_extract(payload, '$.albumId') = ? LIMIT 1"_s,
                                         {albumId})
                                 .has_value();
        if (!pending)
            store().replaceAlbumContent(albumId, children);
    } catch (const NetworkError &error) {
        // `removeAlbum` writes: a database error here is caught by the caller (a handler's own exception is not caught
        // by the handlers next to it).
        if (error.kind() == NetworkError::Kind::NotFound)
            store().removeAlbum(albumId);
        else if (error.kind() == NetworkError::Kind::Unauthorized)
            Q_EMIT unauthorized();
        else if (error.kind() != NetworkError::Kind::Cancelled)
            Q_EMIT collectionError(error.description());
    }
}

void SyncEngine::refreshPlaces(bool force)
{
    if (!m_features.has(ServerFeature::Places))
        return;
    try {
        const auto fetched = store().syncDouble(Key::placesFetched);
        if (!force && fetched && now() - *fetched < 1800)
            return;
        store().replacePlaces(api()->listPlaces(m_features.has(ServerFeature::PlaceCountry)));
        store().setSyncValue(Key::placesFetched, QString::number(now(), 'f', 0));
    } catch (const NetworkError &error) {
        if (error.kind() != NetworkError::Kind::Cancelled)
            Q_EMIT collectionError(error.description());
    } catch (const SqlError &error) {
        Q_EMIT collectionError(error.message());
    }
}

void SyncEngine::refreshPlaceContent(const QString &place)
{
    try {
        std::vector<MediaItem> items;
        for (auto &child : api()->placeContent(place))
            items.push_back(child.item);
        store().replacePlaceContent(place, items);
    } catch (const NetworkError &error) {
        if (error.kind() == NetworkError::Kind::NotFound) {
            // The server knows no place of this name (a link to a place that is gone, a typed name): its page is
            // empty and says so; that is no error to report.
            try {
                store().replacePlaceContent(place, {});
            } catch (const SqlError &sqlError) {
                Q_EMIT collectionError(sqlError.message());
            }
        } else if (error.kind() != NetworkError::Kind::Cancelled) {
            Q_EMIT collectionError(error.description());
        }
    } catch (const SqlError &error) {
        Q_EMIT collectionError(error.message());
    }
}

} // namespace ncp::store
