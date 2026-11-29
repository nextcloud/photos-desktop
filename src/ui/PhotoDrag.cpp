// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotoDrag.h"

#include "core/AppModel.h"
#ifdef Q_OS_WIN
#include "ShellWinDrag.h" // win-shell
#endif

#include <QDateTime>
#include <QDir>
#include <QDrag>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <filesystem>

Q_LOGGING_CATEGORY(lcDrag, "ncp.drag")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace DragOut = domain::ShellDragOut;

QVariant PromisedFilesMimeData::retrieveData(const QString &mimeType, QMetaType type) const
{
    if (waitForFiles && mimeType == u"text/uri-list")
        waitForFiles();
    return QMimeData::retrieveData(mimeType, type);
}

PhotoDrag::PhotoDrag(QObject *parent)
    : QObject(parent)
{
#ifdef Q_OS_WIN
    ShellWinDrag::ensureRegistered(); // win-shell: FileGroupDescriptorW / FileContents on Qt's data object
#endif
}

bool PhotoDrag::platformUsesVirtualFiles()
{
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

QString PhotoDrag::freeName(const QString &folder, const QString &name, const QStringList &taken)
{
    const QString clean = name.isEmpty() ? u"photo"_s : QString(name).replace(u'/', u'-');
    const qsizetype dot = clean.lastIndexOf(u'.');
    for (int n = 1;; ++n) {
        QString candidate = clean;
        if (n > 1)
            candidate = dot > 0 ? clean.left(dot) + u" (%1)"_s.arg(n) + clean.mid(dot) : clean + u" (%1)"_s.arg(n);
        if (!taken.contains(candidate, Qt::CaseInsensitive) && !QFileInfo::exists(QDir(folder).filePath(candidate)))
            return candidate;
    }
}

namespace {

struct Work
{
    QString cached;
    QUrl url;
    QString target;
    double timestamp = 0;
};

/// Folders of earlier drags are removed after a day (the drop target has its copy by then).
void removeOldDragFolders(const QString &root)
{
    const QDir dir(root);
    const QDateTime limit = QDateTime::currentDateTime().addDays(-1);
    for (const auto &info : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (info.lastModified() < limit)
            QDir(info.absoluteFilePath()).removeRecursively();
    }
}

QString dragRoot()
{
    return core::AppModel::cacheRoot() + u"/drag"_s;
}

QString newDragFolder()
{
    removeOldDragFolders(dragRoot());
    const QString folder = dragRoot() + u'/' + QString::number(QDateTime::currentMSecsSinceEpoch());
    return QDir().mkpath(folder) ? folder : QString();
}

void keepCaptureTime(const QString &file, double timestamp)
{
    if (timestamp <= 0)
        return;
    QFile handle(file);
    if (handle.open(QIODevice::ReadWrite))
        handle.setFileTime(QDateTime::fromSecsSinceEpoch(qint64(timestamp)), QFileDevice::FileModificationTime);
}

/// Downloads (or copies a cached original) to the work's target. Blocking; for a worker thread.
void fetchOne(const net::DavClient &dav, const Work &work)
{
    try {
        if (work.cached.isEmpty() || !QFile::copy(work.cached, work.target))
            dav.download(work.url, work.target);
        keepCaptureTime(work.target, work.timestamp);
    } catch (const net::NetworkError &error) {
        qCWarning(lcDrag) << "could not download a dragged photo:" << error.description();
    }
}

} // namespace

void PhotoDrag::setProgress(bool preparing, int prepared, int total)
{
    m_preparing = preparing;
    m_prepared = prepared;
    m_total = total;
    Q_EMIT progressChanged();
}

PhotoDrag::Prepared PhotoDrag::prepare(core::Session *session, const QVariantList &fileIds, bool virtualFiles, bool dryRun)
{
    Prepared result;
    std::vector<MediaItem> items;
    for (const auto &value : fileIds) {
        if (const auto item = session->store().anyItem(value.toLongLong()))
            items.push_back(*item);
    }
    if (items.empty()) {
        result.error = tr("There is nothing to drag.");
        return result;
    }
    // Local data first: the desktop client's copy or an offline file (Session::localCopy), then a cached original.
    const auto entries = DragOut::plan(items, [session](const MediaItem &item) {
        QString local = session->localCopy(item.fileId);
        if (local.isEmpty())
            local = session->pipeline()->cachedOriginal(item.fileId, item.etag);
        return local;
    });
    result.downloads = DragOut::downloadsNeeded(entries);
    if (result.downloads > maxDownloads) {
        result.error = tr("Drag at most %n photos that are not on this computer yet, or use Export….", nullptr, maxDownloads);
        return result;
    }
    auto *mime = new PromisedFilesMimeData;
    result.mime = mime;
    mime->entries = entries;
    QJsonArray ids;
    for (const auto &entry : entries)
        ids.append(entry.fileId);
    mime->setData(itemsMimeType, QJsonDocument(QJsonObject{{u"account"_s, session->accountId()}, {u"fileIds"_s, ids}}).toJson(QJsonDocument::Compact));
    const auto connection = session->connection();

    // win-shell: virtual files when something must be downloaded (Windows): nothing downloads before the drop.
    if (virtualFiles && result.downloads > 0) {
        result.virtualFiles = true;
        mime->setData(virtualFilesMimeType, QByteArray::number(qsizetype(entries.size())));
        if (!dryRun) {
            const QString folder = newDragFolder();
            QPointer<PhotoDrag> self(this);
            const int count = int(entries.size());
            mime->fetch = [self, connection, entries, folder, count](int index) -> QString {
                if (!self || index < 0 || index >= count)
                    return {};
                return self->fetchVirtual(connection, entries[size_t(index)], folder, index, count);
            };
        }
        return result;
    }

    // File URLs: local copies as they are (or as hard links under the photo's name), the rest downloaded during the drag.
    const QString folder = dryRun ? dragRoot() + u"/<drag>"_s : newDragFolder();
    if (folder.isEmpty()) {
        result.error = tr("The photos could not be prepared for the drag.");
        delete mime;
        result.mime = nullptr;
        return result;
    }
    QList<QUrl> urls;
    std::vector<Work> work;
    for (const auto &entry : entries) {
        if (entry.direct) {
            urls.append(QUrl::fromLocalFile(entry.localSource));
            continue;
        }
        const QString target = QDir(folder).filePath(entry.name);
        urls.append(QUrl::fromLocalFile(target));
        if (dryRun)
            continue;
        // A local copy goes in under the photo's name at once (a hard link costs nothing); otherwise it is copied or
        // downloaded while the drag runs.
        if (!entry.localSource.isEmpty()) {
            std::error_code error;
            std::filesystem::create_hard_link(std::filesystem::path(entry.localSource.toStdU16String()),
                                              std::filesystem::path(target.toStdU16String()), error);
            if (!error)
                continue;
        }
        work.push_back({entry.localSource, connection.originalUrl(entry.remotePath), target, entry.timestamp});
    }
    mime->setUrls(urls);
    if (work.empty())
        return result;

    const quint64 generation = ++m_generation;
    setProgress(true, 0, int(work.size()));
    QPointer<PhotoDrag> self(this);
    QtConcurrent::run([work, connection, self, generation] {
        const net::DavClient dav(connection);
        for (const auto &w : work) {
            fetchOne(dav, w);
            QMetaObject::invokeMethod(self, [self, generation] {
                if (self && generation == self->m_generation)
                    self->setProgress(true, self->m_prepared + 1, self->m_total);
            });
        }
    }).then(this, [this, generation] {
        if (generation == m_generation)
            setProgress(false, m_prepared, m_total);
    });
    mime->waitForFiles = [self, generation] {
        if (!self || !self->m_preparing || generation != self->m_generation)
            return;
        QEventLoop loop;
        QObject::connect(self, &PhotoDrag::progressChanged, &loop, [&loop, self] {
            if (!self || !self->m_preparing)
                loop.quit();
        });
        QTimer::singleShot(10 * 60'000, &loop, &QEventLoop::quit);
        loop.exec();
    };
    return result;
}

QString PhotoDrag::fetchVirtual(const net::ServerConnection &connection, const DragOut::Entry &entry, const QString &folder,
                                int index, int count)
{
    if (!entry.localSource.isEmpty())
        return entry.localSource;
    if (folder.isEmpty())
        return {};
    const QString target = QDir(folder).filePath(entry.name);
    const QFileInfo existing(target);
    if (existing.isFile() && (entry.size <= 0 || existing.size() == entry.size))
        return target; // asked for again (Explorer may read a stream twice)
    // One download at a time, while the drop waits (Explorer shows its own progress; the grid shows ours).
    const quint64 generation = ++m_generation;
    setProgress(true, index, count);
    const Work work{{}, connection.originalUrl(entry.remotePath), target, entry.timestamp};
    QFutureWatcher<void> watcher;
    QEventLoop loop;
    connect(&watcher, &QFutureWatcher<void>::finished, &loop, &QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run([connection, work] { fetchOne(net::DavClient(connection), work); }));
    if (!watcher.isFinished())
        loop.exec();
    if (generation == m_generation)
        setProgress(false, index + 1, count);
    return QFileInfo(target).isFile() ? target : QString();
}

bool PhotoDrag::start(QQuickItem *source, core::Session *session, const QVariantList &fileIds)
{
    if (!source || !session || fileIds.isEmpty())
        return false;
    if (m_preparing) {
        Q_EMIT message(tr("The photos of the last drag are still being downloaded."));
        return false;
    }
    const Prepared prepared = prepare(session, fileIds, platformUsesVirtualFiles(), false);
    if (!prepared.mime) {
        if (!prepared.error.isEmpty())
            Q_EMIT message(prepared.error);
        return false;
    }

    auto *drag = new QDrag(source);
    drag->setMimeData(prepared.mime);
    // The first photo's tile, with a count when there are more.
    const auto first = session->store().anyItem(fileIds.first().toLongLong());
    QImage image;
    if (first) {
        media::ImageKey key;
        key.fileId = first->fileId;
        key.etag = first->etag;
        key.mimeType = first->mimeType;
        key.hasPreview = first->hasPreview;
        image = session->pipeline()->cached(key);
    }
    if (!image.isNull()) {
        image = image.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (fileIds.size() > 1) {
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            const QRect badge(image.width() - 30, 2, 28, 20);
            painter.setBrush(QColor(0x00, 0x82, 0xc9));
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(badge, 10, 10);
            painter.setPen(Qt::white);
            painter.drawText(badge, Qt::AlignCenter, QString::number(fileIds.size()));
        }
        drag->setPixmap(QPixmap::fromImage(image));
        drag->setHotSpot(QPoint(image.width() / 2, image.height() / 2));
    }
    drag->exec(Qt::CopyAction, Qt::CopyAction);
    return true;
}

bool PhotoDrag::startLocal(QQuickItem *source, const QStringList &paths)
{
    if (!source || paths.isEmpty())
        return false;
    QList<QUrl> urls;
    for (const auto &path : paths) {
        if (QFileInfo(path).isFile())
            urls.append(QUrl::fromLocalFile(path));
    }
    if (urls.isEmpty())
        return false;
    auto *mime = new QMimeData;
    mime->setUrls(urls);
    auto *drag = new QDrag(source);
    drag->setMimeData(mime);
    drag->exec(Qt::CopyAction, Qt::CopyAction);
    return true;
}

QVariantMap PhotoDrag::describe(core::Session *session, const QVariantList &fileIds, const QString &mode)
{
    if (!session || fileIds.isEmpty())
        return {{u"error"_s, u"nothing selected"_s}};
    const bool virtualFiles = mode.isEmpty() ? platformUsesVirtualFiles() : mode == u"virtual";
    const Prepared prepared = prepare(session, fileIds, virtualFiles, true);
    if (!prepared.mime)
        return {{u"error"_s, prepared.error}};
    QVariantMap result;
    result[u"mode"_s] = prepared.virtualFiles ? u"virtual"_s : u"files"_s;
    result[u"formats"_s] = prepared.mime->formats();
    QStringList urls;
    for (const auto &url : prepared.mime->urls())
        urls.append(url.toString());
    result[u"urls"_s] = urls;
    result[u"downloads"_s] = prepared.downloads;
    QStringList names;
    int direct = 0;
    for (const auto &entry : prepared.mime->entries) {
        names.append(entry.name);
        direct += entry.direct;
    }
    result[u"names"_s] = names;
    result[u"direct"_s] = direct;
    if (prepared.virtualFiles)
        result[u"descriptorBytes"_s] = int(DragOut::fileGroupDescriptor(prepared.mime->entries).size());
    delete prepared.mime;
    return result;
}

} // namespace ncp::ui
