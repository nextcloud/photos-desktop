// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalViewerModel.h"

#include "core/LocalFiles.h"
#include "core/Uploads.h"

#include <QFile>
#include <QFileInfo>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace ncp::ui {

LocalViewerModel::LocalViewerModel(QObject *parent)
    : QObject(parent)
{
}

bool LocalViewerModel::isVideo() const
{
    return !m_path.isEmpty() && core::LocalFiles::isVideo(m_path);
}

void LocalViewerModel::setPath(const QString &value)
{
    const QString path = core::LocalFiles::localPath(value);
    if (path == m_path)
        return;
    m_path = path.isEmpty() ? QString() : QFileInfo(path).absoluteFilePath();
    Q_EMIT pathChanged();
    load();
}

void LocalViewerModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    recheck();
}

void LocalViewerModel::setUploads(QObject *uploads)
{
    if (m_uploads == uploads)
        return;
    if (m_uploads)
        disconnect(m_uploads, nullptr, this, nullptr);
    m_uploads = uploads;
    if (auto *queue = qobject_cast<core::Uploads *>(uploads)) {
        connect(queue, &core::Uploads::uploaded, this, [this](const QString &localPath, qint64 fileId) {
            if (localPath == m_path)
                setPresence(OnServer, fileId);
        });
        connect(queue, &core::Uploads::summaryChanged, this, [this, queue] {
            if (m_presence == Uploading && !queue->isQueued(m_path))
                recheck(); // cancelled or failed
            else if ((m_presence == NotOnServer || m_presence == CheckFailed) && queue->isQueued(m_path))
                setPresence(Uploading);
        });
    }
    Q_EMIT sessionChanged();
}

void LocalViewerModel::load()
{
    const quint64 generation = ++m_generation;
    m_info = {};
    Q_EMIT infoChanged();
    if (m_path.isEmpty()) {
        m_files.clear();
        Q_EMIT filesChanged();
        setPresence(Unknown);
        return;
    }
    // The neighbours: listed once per folder; until then the file alone.
    const QString folder = QFileInfo(m_path).absolutePath();
    if (folder != m_listedFolder || !m_files.contains(m_path)) {
        m_listedFolder = folder;
        m_files = {m_path};
        Q_EMIT filesChanged();
        const QString path = m_path;
        QtConcurrent::run([path] { return core::LocalFiles::neighbours(path); }).then(this, [this, folder](const QStringList &files) {
            if (folder != m_listedFolder)
                return;
            m_files = files.contains(m_path) ? files : QStringList{m_path};
            Q_EMIT filesChanged();
        });
    } else {
        Q_EMIT filesChanged(); // the index moved
    }
    const QString path = m_path;
    QtConcurrent::run([path] { return core::LocalFiles::fileInfo(path); }).then(this, [this, generation](const QVariantMap &info) {
        if (generation != m_generation)
            return;
        m_info = info;
        Q_EMIT infoChanged();
    });
    recheck();
}

void LocalViewerModel::setPresence(int presence, qint64 fileId)
{
    m_presence = presence;
    m_remoteFileId = fileId;
    Q_EMIT presenceChanged();
}

void LocalViewerModel::recheck()
{
    if (m_path.isEmpty())
        return;
    core::Session *session = m_session;
    if (!session || session->signedOut()) {
        setPresence(NoAccount);
        return;
    }
    if (auto *queue = qobject_cast<core::Uploads *>(m_uploads.data()); queue && queue->isQueued(m_path)) {
        setPresence(Uploading);
        return;
    }
    setPresence(Checking);
    const quint64 generation = m_generation;
    const auto connection = session->connection();
    QStringList folders = session->features().userConfig.photosSourceFolders;
    const QString uploadFolder = session->features().userConfig.photosLocation;
    bool covered = false;
    for (const auto &folder : folders)
        covered = covered || folder == u"/" || uploadFolder == folder || uploadFolder.startsWith(folder + u'/');
    if (!covered && !uploadFolder.isEmpty())
        folders.append(uploadFolder);
    const QFileInfo info(m_path);
    const QString name = info.fileName();
    const qint64 size = info.size();
    QtConcurrent::run([connection, folders, name, size]() -> std::pair<int, qint64> {
        try {
            if (const auto id = core::LocalFiles::findOnServer(connection, folders, name, size))
                return {OnServer, *id};
            return {NotOnServer, 0};
        } catch (const net::NetworkError &) {
            return {CheckFailed, 0};
        }
    }).then(this, [this, generation](const std::pair<int, qint64> &result) {
        if (generation != m_generation || m_presence != Checking)
            return;
        setPresence(result.first, result.second);
    });
}

void LocalViewerModel::next()
{
    const int i = index();
    if (i >= 0 && i + 1 < m_files.size())
        setPath(m_files.at(i + 1));
}

void LocalViewerModel::previous()
{
    const int i = index();
    if (i > 0)
        setPath(m_files.at(i - 1));
}

void LocalViewerModel::first()
{
    if (!m_files.isEmpty())
        setPath(m_files.first());
}

void LocalViewerModel::last()
{
    if (!m_files.isEmpty())
        setPath(m_files.last());
}

bool LocalViewerModel::trash()
{
    if (m_path.isEmpty())
        return false;
    const int i = index();
    QString unused = m_path;
    if (!QFile::moveToTrash(unused))
        return false;
    QStringList files = m_files;
    files.removeAt(i);
    m_files = files;
    if (files.isEmpty()) {
        m_path.clear();
        Q_EMIT filesChanged();
        Q_EMIT pathChanged();
        Q_EMIT emptied();
        return true;
    }
    setPath(files.at(std::min(i, int(files.size()) - 1)));
    return true;
}

QString LocalViewerModel::imageSource(int maxPixels) const
{
    if (m_path.isEmpty())
        return {};
    return u"image://local/"_s + QString::fromLatin1(QUrl::toPercentEncoding(m_path)) + u"?max="_s + QString::number(maxPixels);
}

QUrl LocalViewerModel::fileUrl() const
{
    return QUrl::fromLocalFile(m_path);
}

} // namespace ncp::ui
