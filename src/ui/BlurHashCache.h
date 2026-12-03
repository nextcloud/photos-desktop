// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// BlurHash placeholders for the grid (SPEC §5.5, Apple §5.5.1 "show nc:metadata-blurhash while loading"): the strings
// are read from the index only for tiles on screen whose preview is not there yet (a batch query off the GUI
// thread), decoded to a tiny image there, and kept in a bounded cache.

#pragma once

#include "model/Model.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QSize>

namespace ncp::ui {

class BlurHashCache : public QObject
{
    Q_OBJECT
public:
    explicit BlurHashCache(QObject *parent = nullptr);

    /// The decoded placeholder, or a null image (then ask with `fetch`).
    QImage image(FileId fileId) const { return m_images.value(fileId); }
    /// Whether it is worth asking for a file (not known to have no blurhash, not already asked for).
    bool shouldFetch(FileId fileId) const;
    /// Reads and decodes the blurhashes of these files (with their pixel size, for the aspect) from the database.
    void fetch(const QString &databasePath, const QHash<FileId, QSize> &files);
    void clear();

    static constexpr int maxImages = 3000;
    /// The decoded size: at most 32 px on the longer side, in the photo's aspect.
    static QSize decodedSize(const QSize &photo);

Q_SIGNALS:
    void ready();

private:
    QHash<FileId, QImage> m_images;
    QList<FileId> m_order;
    QSet<FileId> m_pending;
    QSet<FileId> m_none;
    bool m_running = false;
    QString m_queuedPath;
    QHash<FileId, QSize> m_queued;
};

} // namespace ncp::ui
