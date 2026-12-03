// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: smart offline (SPEC §7.19, Apple §15.8.1) for one account: keeps the photos the user most likely wants
// without a connection — the last months, favourites, the coming days' "On this day", albums opened and photos viewed
// lately, covers — within the budget of Settings › Storage (Off / 1 / 5 / 20 GB, Small by default; per computer).
// domain::SmartOffline decides what is wanted (CacheImportance's scores); this carries it out on a worker thread after
// a sync (at most every 10 minutes, 150 downloads a pass): removing in every pass, downloading only on an unmetered
// network (QNetworkInformation: not metered, not cellular) and not in a power-saving mode. Photos are kept as previews
// of 2048 px (WebP where smaller) or, with "Keep originals", as originals (videos always as previews), in the account's
// SmartOffline folder outside the caches. The image pipeline reads a kept preview before it asks the server (decoded to
// the size asked for, not copied into the cache); reading it sets the file's time, the "last used" of the LRU.
// Ported in spirit from photos-apple: PhotosCore/SmartOfflineManager.swift.

#pragma once

#include "domain/SmartOffline.h"
#include "model/Model.h"
#include "net/Client.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QThreadPool>
#include <QVariantMap>

#include <atomic>
#include <memory>

namespace ncp::core {

class Session;

class SmartOfflineManager : public QObject
{
    Q_OBJECT
public:
    /// The manager of a session (made on first use; a child of the session).
    static SmartOfflineManager *of(Session *session);
    ~SmartOfflineManager() override;

    // Settings (per computer)
    static domain::SmartOffline::Budget budget();
    static void setBudget(domain::SmartOffline::Budget budget);
    static domain::SmartOffline::Quality quality();
    static void setQuality(domain::SmartOffline::Quality quality);

    /// The network and power conditions now: whether a pass may download (domain::SmartOffline::mayDownload).
    static bool mayDownloadNow(QString *why = nullptr);
    /// Whether the connection is metered (QNetworkInformation: marked metered, or cellular). Also for offline albums.
    static bool isMetered();
    /// Whether a power-saving mode is on (macOS Low Power Mode, Windows battery saver, Linux's low-power profile).
    static bool isPowerSaving();

    /// Runs a pass soon (throttled to every 10 minutes unless `force`).
    void requestPass(bool force = false);
    bool isRunning() const { return m_running; }
    /// Removes every kept file (Off, or the user's "Remove").
    void removeAll();

    /// A kept preview of this version of the file at least `bucket` px, or empty (any thread).
    QString keptPreview(FileId fileId, const QString &etag, int bucket) const;
    /// A kept original of this version of the file, or empty (any thread).
    QString keptOriginal(FileId fileId, const QString &etag) const;
    bool isKept(FileId fileId) const;

    /// What is kept and what a pass last did (Settings, automation).
    QVariantMap state() const;

    static constexpr int foregroundLimit = 150;
    static constexpr int passInterval = 600; // seconds

Q_SIGNALS:
    void changed();

private:
    explicit SmartOfflineManager(Session *session);
    /// What is kept, by file id (shared with the pipeline's resolver, any thread).
    struct KeptIndex;
    struct Outcome
    {
        int downloaded = 0;
        int evicted = 0;
        int remaining = 0;
        QString skipped; // why nothing was downloaded
        QString error;
    };
    void reloadIndex();
    static Outcome runPass(const QString &databasePath, const QString &directory, const net::ServerConnection &connection,
                           domain::SmartOffline::Budget budget, domain::SmartOffline::Quality quality,
                           const net::CancelTokenPtr &cancel);

    Session *m_session;
    QString m_directory;
    QThreadPool m_pool;
    std::shared_ptr<KeptIndex> m_kept;
    bool m_running = false;
    bool m_again = false;
    qint64 m_lastPass = 0;
    QVariantMap m_last;
    QVariantMap m_summary;
    /// Stops a running pass, also in the middle of a download (shutdown does not wait for a request's timeout).
    net::CancelTokenPtr m_cancel;
};

} // namespace ncp::core
