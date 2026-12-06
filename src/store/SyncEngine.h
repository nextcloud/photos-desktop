// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Keeps the local index in sync with the server (SPEC §5.5): initial sync with keyset paging, incremental sync by root
// ETag and delta SEARCH, the favourites check, and a resumable reconciliation with the mass-delete guard. Lives on its
// own thread; all network calls are blocking there. Ported from photos-apple: PhotosStore/Sync/SyncEngine.swift.

#pragma once

#include "AccountStore.h"
#include "net/PhotosApi.h"

#include <QObject>

#include <memory>

namespace ncp::store {

struct SyncStatus
{
    Q_GADGET
    Q_PROPERTY(State state MEMBER state)
    Q_PROPERTY(int itemsFetched MEMBER itemsFetched)
    Q_PROPERTY(QString message MEMBER message)
    Q_PROPERTY(double lastSync MEMBER lastSync)
public:
    enum class State { Idle, InitialSync, Syncing, Reconciling, Offline, Failed, Unauthorized };
    Q_ENUM(State)
    State state = State::Idle;
    int itemsFetched = 0;
    QString message;
    double lastSync = 0;
    bool isWorking() const { return state == State::InitialSync || state == State::Syncing || state == State::Reconciling; }
};

class SyncEngine : public QObject
{
    Q_OBJECT
public:
    enum class Reconcile { IfDue = 0, Opened = 1, Refresh = 2, Now = 3 };
    Q_ENUM(Reconcile)

    SyncEngine(QString databasePath, net::ServerConnection connection, ServerFeatures features);
    ~SyncEngine() override;

    /// Thread-safe: stops a running sync soon.
    void cancel();

    static constexpr int searchLimit = 20'000;
    static constexpr double reconcileInterval = 600;
    static constexpr double massDeleteConfirmationDelay = 3600;

public Q_SLOTS:
    void sync(int reconcile = 0);
    void updateFeatures(const ncp::ServerFeatures &features);
    void refreshAlbums(bool force = false);
    void refreshAlbumContent(const QString &albumId, bool force = false);
    void refreshPlaces(bool force = false);
    void refreshPlaceContent(const QString &place);

Q_SIGNALS:
    void statusChanged(const ncp::store::SyncStatus &status);
    void unauthorized();
    /// A Photos API answered 404 that should be there: features need to be detected again.
    void featuresOutdated();
    void collectionError(const QString &message);

private:
    struct Root
    {
        QString folder;
        QString etag; // empty when unknown
    };

    void performSync(Reconcile request);
    AccountStore &store();
    std::unique_ptr<net::PhotosApi> api();
    QList<dav::QName> indexProperties() const;
    QStringList mimeTypes() const;
    QStringList scopes() const;
    QList<Root> existingRoots(const QStringList &folders);
    void initialSync(const QList<Root> &roots);
    QList<Root> incrementalSync(const QList<Root> &roots);
    void syncFavorites(const QStringList &folders);
    bool reconcileDue(Reconcile request, bool owed, bool targeted = false);
    void reconcile(const QStringList &folders, const QList<Root> &roots);
    // memory-perf: the targeted walk (Apple §22.4.2, SyncFolderTree).
    void snapshotFolders(const QList<Root> &roots, const QString &walk);
    /// Returns whether a folder could not be listed (another walk is owed).
    bool targetedReconcile(const QList<Root> &roots);
    void applyRemovals(const QList<FileId> &missing, bool complete);
    void upsertFromServer(const std::vector<MediaItem> &items);
    /// Reads an album's content from the server into the store; throws `SqlError`.
    void fetchAlbumContent(const Album &album);
    QSet<FileId> pendingFileIds();
    void storeRootETags(const QList<Root> &roots);
    void publish(SyncStatus::State state, int count = 0, const QString &message = {});
    bool excludedByNomedia(const QString &path) const;
    void handleError(const net::NetworkError &error);

    QString m_databasePath;
    net::ServerConnection m_connection;
    ServerFeatures m_features;
    std::unique_ptr<AccountStore> m_store;
    net::CancelTokenPtr m_cancel;
    bool m_running = false;
    int m_requested = -1;
    SyncStatus m_status;
};

} // namespace ncp::store

Q_DECLARE_METATYPE(ncp::store::SyncStatus)
Q_DECLARE_METATYPE(ncp::ServerFeatures)
