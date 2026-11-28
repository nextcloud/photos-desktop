// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotoDrag.h"

#include "core/AppModel.h"

#include <QDateTime>
#include <QDir>
#include <QDrag>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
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

QVariant PromisedFilesMimeData::retrieveData(const QString &mimeType, QMetaType type) const
{
    if (waitForFiles && mimeType == u"text/uri-list")
        waitForFiles();
    return QMimeData::retrieveData(mimeType, type);
}

PhotoDrag::PhotoDrag(QObject *parent)
    : QObject(parent)
{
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

void keepCaptureTime(const QString &file, double timestamp)
{
    if (timestamp <= 0)
        return;
    QFile handle(file);
    if (handle.open(QIODevice::ReadWrite))
        handle.setFileTime(QDateTime::fromSecsSinceEpoch(qint64(timestamp)), QFileDevice::FileModificationTime);
}

} // namespace

bool PhotoDrag::start(QQuickItem *source, core::Session *session, const QVariantList &fileIds)
{
    if (!source || !session || fileIds.isEmpty())
        return false;
    if (m_preparing) {
        Q_EMIT message(tr("The photos of the last drag are still being downloaded."));
        return false;
    }
    std::vector<MediaItem> items;
    QStringList cached;
    int missing = 0;
    for (const auto &value : fileIds) {
        const auto item = session->store().anyItem(value.toLongLong());
        if (!item)
            continue;
        const QString local = session->pipeline()->cachedOriginal(item->fileId, item->etag);
        missing += local.isEmpty();
        items.push_back(*item);
        cached.append(local);
    }
    if (items.empty())
        return false;
    if (missing > maxDownloads) {
        Q_EMIT message(tr("Drag at most %n photos that are not on this computer yet, or use Export….", nullptr, maxDownloads));
        return false;
    }

    const QString root = core::AppModel::cacheRoot() + u"/drag"_s;
    removeOldDragFolders(root);
    const QString folder = root + u'/' + QString::number(QDateTime::currentMSecsSinceEpoch());
    if (!QDir().mkpath(folder))
        return false;

    QList<QUrl> urls;
    QStringList taken;
    std::vector<Work> work;
    QJsonArray ids;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto &item = items[i];
        const QString name = freeName(folder, item.name, taken);
        taken.append(name);
        const QString target = QDir(folder).filePath(name);
        urls.append(QUrl::fromLocalFile(target));
        ids.append(item.fileId);
        // A cached original goes in under its own name at once (a hard link costs nothing); otherwise it is copied or
        // downloaded while the drag runs.
        if (!cached[qsizetype(i)].isEmpty()) {
            std::error_code error;
            std::filesystem::create_hard_link(std::filesystem::path(cached[qsizetype(i)].toStdU16String()),
                                              std::filesystem::path(target.toStdU16String()), error);
            if (!error)
                continue;
        }
        work.push_back({cached[qsizetype(i)], session->connection().originalUrl(item.path), target, item.timestamp()});
    }

    auto *mime = new PromisedFilesMimeData;
    mime->setUrls(urls);
    mime->setData(itemsMimeType, QJsonDocument(QJsonObject{{u"account"_s, session->accountId()}, {u"fileIds"_s, ids}}).toJson(QJsonDocument::Compact));

    if (!work.empty()) {
        const quint64 generation = ++m_generation;
        m_preparing = true;
        m_prepared = 0;
        m_total = int(work.size());
        Q_EMIT progressChanged();
        const auto connection = session->connection();
        QPointer<PhotoDrag> self(this);
        QtConcurrent::run([work, connection, self, generation] {
            const net::DavClient dav(connection);
            for (const auto &w : work) {
                try {
                    if (w.cached.isEmpty() || !QFile::copy(w.cached, w.target))
                        dav.download(w.url, w.target);
                    keepCaptureTime(w.target, w.timestamp);
                } catch (const net::NetworkError &error) {
                    qCWarning(lcDrag) << "could not download a dragged photo:" << error.description();
                }
                QMetaObject::invokeMethod(self, [self, generation] {
                    if (self && generation == self->m_generation) {
                        ++self->m_prepared;
                        Q_EMIT self->progressChanged();
                    }
                });
            }
        }).then(this, [this, generation] {
            if (generation != m_generation)
                return;
            m_preparing = false;
            Q_EMIT progressChanged();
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
    }

    auto *drag = new QDrag(source);
    drag->setMimeData(mime);
    // The first photo's tile, with a count when there are more.
    media::ImageKey key;
    key.fileId = items.front().fileId;
    key.etag = items.front().etag;
    key.mimeType = items.front().mimeType;
    key.hasPreview = items.front().hasPreview;
    QImage image = session->pipeline()->cached(key);
    if (!image.isNull()) {
        image = image.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (items.size() > 1) {
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            const QRect badge(image.width() - 30, 2, 28, 20);
            painter.setBrush(QColor(0x00, 0x82, 0xc9));
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(badge, 10, 10);
            painter.setPen(Qt::white);
            painter.drawText(badge, Qt::AlignCenter, QString::number(items.size()));
        }
        drag->setPixmap(QPixmap::fromImage(image));
        drag->setHotSpot(QPoint(image.width() / 2, image.height() / 2));
    }
    drag->exec(Qt::CopyAction, Qt::CopyAction);
    return true;
}

} // namespace ncp::ui
