// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BlurHashCache.h"

#include "media/Decoders.h"
#include "store/AccountStore.h"

#include <QLoggingCategory>
#include <QThreadStorage>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcBlurHash, "ncp.ui.blurhash")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
store::AccountStore &reader(const QString &path)
{
    static QThreadStorage<QHash<QString, store::AccountStore *>> storage;
    auto &map = storage.localData();
    auto *found = map.value(path);
    if (!found) {
        found = new store::AccountStore(path, store::Database::Mode::ReadOnly);
        map.insert(path, found);
    }
    return *found;
}
} // namespace

BlurHashCache::BlurHashCache(QObject *parent)
    : QObject(parent)
{
}

QSize BlurHashCache::decodedSize(const QSize &photo)
{
    if (photo.width() <= 0 || photo.height() <= 0)
        return {32, 32};
    const double scale = 32.0 / std::max(photo.width(), photo.height());
    return {std::max(4, int(std::lround(photo.width() * scale))), std::max(4, int(std::lround(photo.height() * scale)))};
}

bool BlurHashCache::shouldFetch(FileId fileId) const
{
    return !m_images.contains(fileId) && !m_pending.contains(fileId) && !m_none.contains(fileId);
}

void BlurHashCache::clear()
{
    m_images.clear();
    m_order.clear();
    m_none.clear();
}

void BlurHashCache::fetch(const QString &databasePath, const QHash<FileId, QSize> &files)
{
    if (files.isEmpty() || databasePath.isEmpty())
        return;
    if (m_running) {
        // One query at a time; the newest request (what is on screen now) replaces the queued one.
        m_queuedPath = databasePath;
        m_queued = files;
        return;
    }
    m_running = true;
    for (auto it = files.begin(); it != files.end(); ++it)
        m_pending.insert(it.key());
    auto future = QtConcurrent::run([databasePath, files]() {
        QHash<FileId, QImage> result;
        try {
            QList<FileId> ids = files.keys();
            QStringList list;
            for (const FileId id : ids)
                list.append(QString::number(id));
            const QString in = list.join(u',');
            auto &db = reader(databasePath).db();
            QHash<FileId, QString> hashes;
            auto statement = db.prepare(u"SELECT fileId, blurhash FROM media WHERE blurhash IS NOT NULL AND fileId IN ("_s + in + u')');
            while (statement.step())
                hashes.insert(statement.int64(0), statement.text(1));
            if (hashes.size() < ids.size()) {
                // Children of other people's albums live in collectionMedia.
                auto other = db.prepare(u"SELECT fileId, json_extract(item, '$.blurhash') FROM collectionMedia WHERE fileId IN ("_s +
                                        in + u')');
                while (other.step()) {
                    if (!hashes.contains(other.int64(0)) && !other.isNull(1))
                        hashes.insert(other.int64(0), other.text(1));
                }
            }
            for (const FileId id : ids) {
                const QString hash = hashes.value(id);
                const QSize size = decodedSize(files.value(id));
                result.insert(id, hash.isEmpty() ? QImage() : media::decodeBlurHash(hash, size.width(), size.height()));
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcBlurHash) << error.message();
        }
        return result;
    });
    future.then(this, [this, files](const QHash<FileId, QImage> &result) {
        m_running = false;
        for (auto it = files.begin(); it != files.end(); ++it)
            m_pending.remove(it.key());
        bool any = false;
        for (auto it = result.begin(); it != result.end(); ++it) {
            if (it->isNull()) {
                m_none.insert(it.key());
                continue;
            }
            if (!m_images.contains(it.key()))
                m_order.append(it.key());
            m_images.insert(it.key(), *it);
            any = true;
        }
        while (m_order.size() > maxImages)
            m_images.remove(m_order.takeFirst());
        if (any)
            Q_EMIT ready();
        if (!m_queued.isEmpty()) {
            QHash<FileId, QSize> queued;
            for (auto it = m_queued.begin(); it != m_queued.end(); ++it) {
                if (shouldFetch(it.key()))
                    queued.insert(it.key(), it.value());
            }
            m_queued.clear();
            fetch(m_queuedPath, queued);
        }
    });
}

} // namespace ncp::ui
