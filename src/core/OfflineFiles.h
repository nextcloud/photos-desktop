// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Offline albums, places and selections (SPEC §7.19, Apple §7.19, §15.8.1 basics): originals (or 4096 previews, a
// device setting) are downloaded in the background into the account's Offline folder in the app data folder and kept
// in sync with their album or place (new photos downloaded, removed ones deleted). One per account; the downloads run
// on a thread of their own. Lives on the GUI thread.
// Ported in spirit from photos-apple: PhotosCore/OfflineManager.swift.

#pragma once

#include "model/Model.h"
#include "net/Client.h"

#include <QObject>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QVariant>

namespace ncp::store {
class AccountStore;
}

namespace ncp::core {

class OfflineWorker;

class OfflineFiles : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList pinned READ pinned NOTIFY pinsChanged)
    Q_PROPERTY(QVariantList pins READ pins NOTIFY pinsChanged)
    Q_PROPERTY(int fileCount READ fileCount NOTIFY filesChanged)
    Q_PROPERTY(double totalBytes READ totalBytes NOTIFY filesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY progressChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY progressChanged)
    Q_PROPERTY(bool keepOriginals READ keepOriginals WRITE setKeepOriginals NOTIFY keepOriginalsChanged)

public:
    OfflineFiles(store::AccountStore &store, QString databasePath, QString directory, net::ServerConnection connection,
                 QObject *parent = nullptr);
    ~OfflineFiles() override;

    void start();
    void shutdown();
    void setConnection(const net::ServerConnection &connection);

    QStringList pinned() const { return m_pinned; }
    QVariantList pins() const { return m_pins; }
    int fileCount() const { return m_fileCount; }
    double totalBytes() const { return double(m_totalBytes); }
    bool busy() const { return m_running; }
    QString statusText() const { return m_status; }
    bool keepOriginals() const { return m_keepOriginals; }
    void setKeepOriginals(bool value);
    QString directory() const { return m_directory; }

    /// Whether a file is kept offline (for badges; GUI thread, from memory).
    bool contains(FileId fileId) const { return m_files.contains(fileId); }
    /// The kept original of an item with this ETag, else empty. `originalsOnly`: not a kept preview.
    static QString localFile(store::AccountStore &store, const QString &directory, FileId fileId, const QString &etag,
                             bool originalsOnly);

    Q_INVOKABLE QString albumPinId(const QString &albumId) const;
    Q_INVOKABLE QString placePinId(const QString &place) const;
    Q_INVOKABLE bool isPinned(const QString &pinId) const { return m_pinned.contains(pinId); }
    Q_INVOKABLE void pinAlbum(const QString &albumId, const QString &title);
    Q_INVOKABLE void pinPlace(const QString &place);
    Q_INVOKABLE void pinSelection(const QVariantList &fileIds);
    Q_INVOKABLE void unpin(const QString &pinId);
    /// An album was renamed here: its pin follows.
    void albumRenamed(const QString &oldId, const QString &newId);
    /// Any kept file of an item (original or preview) to show in the viewer.
    Q_INVOKABLE QString displayFile(qint64 fileId);
    Q_INVOKABLE void removeAll();
    /// Reads pinned albums and places from the server and downloads what is missing.
    Q_INVOKABLE void refresh();

Q_SIGNALS:
    void pinsChanged();
    void filesChanged();
    void progressChanged();
    void keepOriginalsChanged();
    void message(const QString &text);
    void unauthorized();
    // To the worker.
    void passRequested(bool full, bool keepOriginals);

private:
    void requestPass(bool full);
    void onProgress(int done, int total, const QString &error);
    void onPassFinished(int downloaded, int failed, const QString &error);
    void reloadState();

    store::AccountStore &m_store;
    QString m_databasePath;
    QString m_directory;
    net::ServerConnection m_connection;
    QThread m_thread;
    OfflineWorker *m_worker = nullptr;
    QTimer m_localPass;
    QTimer m_reload;
    QTimer m_periodic;
    QStringList m_pinned;
    QVariantList m_pins;
    QSet<FileId> m_files;
    int m_fileCount = 0;
    qint64 m_totalBytes = 0;
    bool m_keepOriginals = true;
    bool m_running = false;
    bool m_again = false;
    bool m_againFull = false;
    // memory-perf: offline albums are kept in sync only on connections that are not metered (Apple §7.19); what was
    // held back runs when the connection changes. Pinning something still downloads at once.
    void automaticPass(bool full);
    bool m_heldBack = false;
    bool m_reloading = false;
    bool m_started = false;
    QString m_status;
};

} // namespace ncp::core
