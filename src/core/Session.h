// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The services of one account (SPEC §4.1 `core`): its store, sync engine and outbox (each on its own thread), the image
// pipeline and the server features; the actions the UI calls. Lives on the GUI thread.
// Ported in spirit from photos-apple: PhotosCore/SessionModel.swift.

#pragma once

#include "OfflineFiles.h"
#include "media/ImagePipeline.h"
#include "model/Model.h"
#include "net/Client.h"
#include "store/AccountStore.h"
#include "store/DesktopClient.h"
#include "store/SyncEngine.h"

#include <QObject>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QVariant>

#include <memory>

namespace ncp::store {
class Outbox;
}
namespace ncp::edit {
class EditLibrary;
}

namespace ncp::core {

class Session : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString accountId READ accountId CONSTANT)
    Q_PROPERTY(QString displayName READ displayName NOTIFY accountChanged)
    Q_PROPERTY(QString userId READ userId CONSTANT)
    Q_PROPERTY(QString host READ host CONSTANT)
    Q_PROPERTY(QString serverUrl READ serverUrl CONSTANT)
    Q_PROPERTY(QString initials READ initials NOTIFY accountChanged)
    Q_PROPERTY(int syncState READ syncState NOTIFY syncChanged)
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncChanged)
    Q_PROPERTY(QString syncText READ syncText NOTIFY syncChanged)
    Q_PROPERTY(int itemsFetched READ itemsFetched NOTIFY syncChanged)
    Q_PROPERTY(int pendingOperations READ pendingOperations NOTIFY outboxChanged)
    Q_PROPERTY(int failedOperations READ failedOperations NOTIFY outboxChanged)
    Q_PROPERTY(QString outboxError READ outboxError NOTIFY outboxChanged)
    Q_PROPERTY(QVariantMap features READ featuresMap NOTIFY featuresChanged)
    Q_PROPERTY(QVariantMap summary READ summary NOTIFY summaryChanged)
    Q_PROPERTY(bool signedOut READ signedOut NOTIFY accountChanged)
    // share-offline: offline files (SPEC §7.19) and the desktop client's sync folders (SPEC §5.6).
    Q_PROPERTY(ncp::core::OfflineFiles *offline READ offline CONSTANT)
    Q_PROPERTY(QStringList desktopClientFolders READ desktopClientFolders NOTIFY desktopClientChanged)
    // Editing (D5): the account's edit recipes.
    Q_PROPERTY(QObject *edits READ editsObject CONSTANT)

public:
    Session(Account account, QString appPassword, QString dataDirectory, QString cacheDirectory,
            QObject *parent = nullptr);
    ~Session() override;

    const Account &account() const { return m_account; }
    QString accountId() const { return m_account.id(); }
    QString displayName() const { return m_account.displayName.isEmpty() ? m_account.userId : m_account.displayName; }
    QString userId() const { return m_account.userId; }
    QString host() const { return m_account.host(); }
    QString serverUrl() const { return m_account.serverUrl; }
    QString initials() const;
    int syncState() const { return int(m_status.state); }
    bool syncing() const { return m_status.isWorking(); }
    QString syncText() const;
    int itemsFetched() const { return m_status.itemsFetched; }
    int pendingOperations() const { return m_pending; }
    int failedOperations() const { return m_failed; }
    QString outboxError() const { return m_outboxError; }
    QVariantMap featuresMap() const;
    QVariantMap summary() const;
    bool signedOut() const { return m_account.signedOut; }

    const ServerFeatures &features() const { return m_features; }
    const net::ServerConnection &connection() const { return m_connection; }
    media::ImagePipeline *pipeline() const { return m_pipeline; }
    // Editing (D5)
    edit::EditLibrary *edits() const { return m_edits; }
    QObject *editsObject() const;
    /// The GUI thread's connection to the account database.
    store::AccountStore &store() { return *m_store; }
    QString databasePath() const { return m_databasePath; }
    QString dataDirectory() const { return m_dataDirectory; }

    /// Starts the engines (after construction, once the features are loaded).
    void start();
    /// Stops threads; waits for them.
    void shutdown();

    Q_INVOKABLE void syncNow();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void detectFeatures();
    Q_INVOKABLE void retryFailedOperations();
    Q_INVOKABLE void discardFailedOperations();

    // Items
    Q_INVOKABLE QVariantMap item(qint64 fileId);
    Q_INVOKABLE void setFavorite(const QVariantList &fileIds, bool favorite);
    Q_INVOKABLE void toggleFavorite(qint64 fileId);
    Q_INVOKABLE void deleteItems(const QVariantList &fileIds);
    Q_INVOKABLE void archiveItems(const QVariantList &fileIds, bool archive);
    Q_INVOKABLE void noteViewed(qint64 fileId);
    Q_INVOKABLE void noteAlbumOpened(const QString &albumId); // d8-quality
    Q_INVOKABLE QString webUrl(qint64 fileId) const;
    Q_INVOKABLE void openInBrowser(qint64 fileId) const;
    /// Exports originals into a folder (keeps names; adds " (2)" on collisions).
    Q_INVOKABLE void exportItems(const QVariantList &fileIds, const QString &folder);
    /// A local copy of the original (downloads it first); answers with `originalReady`.
    Q_INVOKABLE void requestOriginal(qint64 fileId);
    Q_INVOKABLE QString cachedOriginal(qint64 fileId);
    Q_INVOKABLE void clearCache();

    // Albums and places
    Q_INVOKABLE void refreshAlbums(bool force = false);
    Q_INVOKABLE void refreshAlbum(const QString &albumId, bool force = false);
    Q_INVOKABLE void refreshPlaces(bool force = false);
    Q_INVOKABLE void refreshPlace(const QString &place);
    Q_INVOKABLE QVariantMap album(const QString &albumId);
    Q_INVOKABLE QString createAlbum(const QString &name);
    Q_INVOKABLE void renameAlbum(const QString &albumId, const QString &newName);
    Q_INVOKABLE void deleteAlbum(const QString &albumId);
    Q_INVOKABLE void addToAlbum(const QString &albumId, const QVariantList &fileIds);
    Q_INVOKABLE void removeFromAlbum(const QString &albumId, const QVariantList &fileIds);
    Q_INVOKABLE void setAlbumCover(const QString &albumId, qint64 fileId);
    Q_INVOKABLE QVariantList recentAlbums(int count = 8);

    // share-offline: sharing (SPEC §7.6), offline files (§7.19), the desktop client's copies (§5.6).
    OfflineFiles *offline() const { return m_offline; }
    QStringList desktopClientFolders() const;
    /// A local original of the current version without downloading: a kept offline original, else the desktop
    /// client's synced copy. Empty when there is none.
    Q_INVOKABLE QString localCopy(qint64 fileId);
    /// Sets the collaborators of an own album (users, groups, `{type: 3}` for a public link) through the outbox.
    Q_INVOKABLE void setAlbumCollaborators(const QString &albumId, const QVariantList &collaborators);

    /// The Photos user config on the server (SPEC §4.7, TL-7, Apple §7.25): changed here at once and written back
    /// through the outbox. Folders are absolute paths without `..`; returns false (and changes nothing) otherwise.
    /// New timeline folders re-index the library.
    Q_INVOKABLE bool setTimelineFolders(const QStringList &folders);
    Q_INVOKABLE bool setUploadFolder(const QString &folder);
    /// A user config value as the server's config API takes it (`photosSourceFolders` is a JSON list), or an empty
    /// string for a path the server would refuse.
    static QString userConfigValue(const QString &key, const QStringList &folders);

    void markSignedOut();

Q_SIGNALS:
    void accountChanged();
    void syncChanged();
    void outboxChanged();
    void featuresChanged();
    void desktopClientChanged();
    void summaryChanged();
    void unauthorized();
    void message(const QString &text);
    void originalReady(qint64 fileId, const QString &path);
    void originalFailed(qint64 fileId, const QString &message);
    void originalProgress(qint64 fileId, double fraction);
    void exportFinished(int count, const QString &folder, const QString &error);
    // To the workers
    void syncRequested(int reconcile);
    void outboxRunRequested();
    void albumsRefreshRequested(bool force);
    void albumRefreshRequested(const QString &albumId, bool force);
    void placesRefreshRequested(bool force);
    void placeRefreshRequested(const QString &place);
    void featuresUpdated(const ncp::ServerFeatures &features);

private:
    void loadFeatures();
    void saveFeatures();
    void writeUserConfig(const QString &key, const QString &value);
    /// Values of the user config still waiting in the outbox (they win over what the server answers meanwhile).
    void applyPendingUserConfig(PhotosUserConfig &config);
    void onStatus(const store::SyncStatus &status);
    void updateSummary();
    /// Tells the user that a change was not stored (and logs why).
    void reportDatabaseError(const store::SqlError &error);
    QList<FileId> ids(const QVariantList &list) const;

    Account m_account;
    net::ServerConnection m_connection;
    QString m_dataDirectory;
    QString m_cacheDirectory;
    QString m_databasePath;
    qint64 m_viewing = 0; // d8-quality: the photo the viewer shows (viewed after a second)
    ServerFeatures m_features;
    std::unique_ptr<store::AccountStore> m_store;
    QThread m_syncThread;
    QThread m_outboxThread;
    store::SyncEngine *m_sync = nullptr;
    store::Outbox *m_outbox = nullptr;
    media::ImagePipeline *m_pipeline = nullptr;
    edit::EditLibrary *m_edits = nullptr; // Editing (D5)
    store::SyncStatus m_status;
    int m_pending = 0;
    int m_failed = 0;
    QString m_outboxError;
    QVariantMap m_summary;
    QTimer m_periodicSync;
    QTimer m_summaryTimer;
    bool m_detecting = false;
    bool m_started = false;
    // share-offline
    OfflineFiles *m_offline = nullptr;
    store::DesktopClient::Copies m_desktopCopies;
};

} // namespace ncp::core
