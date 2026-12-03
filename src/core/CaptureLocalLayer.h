// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Backup you can see (SPEC §7.17.5, Apple §21.1.1): the photos of the backup's sources that are not on the server yet,
// as grid items of their own that the Library merges into the server's timeline at their capture time, with a "Not
// backed up" badge. Read from the backup ledger off the GUI thread (one query, at most one rebuild per 0.8 s); the
// merge runs in the grid model's worker in one pass, so the grid stays as fast as without them.
// Identity: a negative file id, FNV-1a (64 bit, kept to 53 bits so QML's numbers hold it exactly) of the source and
// relative path, the same in every launch.
// Ported in spirit from photos-apple: PhotosCore/Backup/DeviceTimeline.swift, DeviceMediaID.swift.

#pragma once

#include "backup/BackupSettings.h"
#include "store/AccountStore.h"

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariant>

#include <memory>
#include <vector>

namespace ncp::core {

class CaptureLocalLayer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)

public:
    struct Entry
    {
        store::GridItem item;
        QString path;
        QString sourceId;
        QString relativePath;
        /// The backup asked the server about this file and did not find it (layer 4).
        bool checked = false;
    };
    /// Newest first.
    using Snapshot = std::vector<Entry>;

    explicit CaptureLocalLayer(QObject *parent = nullptr);
    ~CaptureLocalLayer() override;
    /// The app's layer (the grid models listen to it); null before one was made.
    static CaptureLocalLayer *instance();

    /// What to show: rows of these sources from this account's ledger; nothing when `active` is false.
    void configure(const QString &databasePath, const backup::BackupSettings &settings, bool active);
    /// The file the backup sends right now (its badge says so).
    void setUploading(const QString &absolutePath);
    /// The ledger changed: rebuild soon.
    void refresh();

    int count() const;
    /// The local file of a layer item, or empty.
    Q_INVOKABLE QString pathFor(qint64 fileId) const;
    /// `sourceId\nrelativePath` of the layer items among `fileIds` (server ids are skipped).
    QStringList keysFor(const QVariantList &fileIds) const;
    /// How many of `fileIds` are layer items.
    Q_INVOKABLE int localCount(const QVariantList &fileIds) const;

    // Thread-safe.
    static std::shared_ptr<const Snapshot> snapshot(const QString &databasePath);
    /// The grid's rows with the layer's merged in by time (both newest first). Only the Library's timeline with
    /// all/photos/videos shows the layer. A file the backup has not checked yet whose capture second is a server
    /// photo's is left out (most likely that photo, uploaded by another app).
    static std::vector<store::GridItem> merge(const std::vector<store::GridItem> &server, const Snapshot &local,
                                              const store::MediaFilter &filter);
    static bool appliesTo(const store::MediaFilter &filter);
    /// FNV-1a 64 of `sourceId/relativePath`, cut to 53 bits and made negative (never 0).
    static FileId idFor(const QString &sourceId, const QString &relativePath);
    /// Builds a snapshot from the ledger (blocking; for a worker thread).
    static Snapshot build(const QString &databasePath, const QStringList &sourceIds, const QHash<QString, QString> &roots,
                          const QString &uploadingPath);

Q_SIGNALS:
    void changed();

private:
    void rebuild();
    QString m_databasePath;
    QStringList m_sourceIds;
    QHash<QString, QString> m_roots;
    bool m_active = false;
    QString m_uploading;
    QTimer m_throttle;
    bool m_running = false;
    bool m_again = false;
    quint64 m_generation = 0;
};

} // namespace ncp::core
