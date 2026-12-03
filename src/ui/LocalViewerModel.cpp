// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalViewerModel.h"

#include "backup/LocalFiles.h"

#include "core/LocalFiles.h"
#include "core/LocalViewLibrary.h" // win-shell
#include "core/LocalViewLive.h"
#include "core/LocalViewRotate.h"
#include "core/Uploads.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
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
        // win-shell: the motion halves of Live Photos are shown with their stills, not as files of their own.
        QtConcurrent::run([path] { return core::LocalViewLive::withoutMotionHalves(core::LocalFiles::neighbours(path), path); })
            .then(this, [this, folder](const QStringList &files) {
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
    findLive(); // win-shell
    recheck();
}

void LocalViewerModel::setPresence(int presence, qint64 fileId)
{
    m_presence = presence;
    m_remoteFileId = fileId;
    Q_EMIT presenceChanged();
    // win-shell: the server's answer finds the photo when the index did not (yet).
    if (presence == OnServer && fileId > 0 && m_libraryFileId == 0)
        setLibrary(fileId, u"server"_s);
}

void LocalViewerModel::recheck()
{
    if (m_path.isEmpty())
        return;
    findInLibrary(); // win-shell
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

// MARK: win-shell — Live Photo pairs, rotate, "Show in Library" (SPEC-2026-11-27 §8.5)

void LocalViewerModel::findLive()
{
    if (!m_livePath.isEmpty() || m_canRotateInPlace) {
        m_livePath.clear();
        m_canRotateInPlace = false;
        Q_EMIT liveChanged();
        Q_EMIT rotationChanged();
    }
    if (m_path.isEmpty())
        return;
    const quint64 generation = m_generation;
    const QString path = m_path;
    QtConcurrent::run([path] {
        // SPEC §5.6: the app never writes into a desktop-client sync folder; such photos get "Save Rotated Copy…".
        const bool synced = !backup::DesktopClient::syncFolderOf(path, backup::DesktopClient::syncFolders()).isEmpty();
        return std::pair{core::LocalViewLive::motionFor(path), !synced && core::LocalViewRotate::canRotateInPlace(path)};
    }).then(this, [this, generation](const std::pair<QString, bool> &result) {
        if (generation != m_generation)
            return;
        m_livePath = result.first;
        m_canRotateInPlace = result.second;
        Q_EMIT liveChanged();
        Q_EMIT rotationChanged();
    });
}

void LocalViewerModel::setLibrary(qint64 fileId, const QString &match)
{
    if (fileId == m_libraryFileId && match == m_libraryMatch)
        return;
    m_libraryFileId = fileId;
    m_libraryMatch = match;
    Q_EMIT libraryChanged();
}

void LocalViewerModel::findInLibrary()
{
    core::Session *session = m_session;
    setLibrary(0, {});
    if (m_path.isEmpty() || !session || session->signedOut())
        return;
    const quint64 generation = m_generation;
    const QString path = m_path;
    const QString databasePath = session->databasePath();
    const QString server = session->connection().serverUrl.toString();
    const QString user = session->connection().userId;
    QtConcurrent::run([path, databasePath, server, user] {
        // The desktop client's sync folders of this account (read-only, SPEC §5.6), then the index.
        const auto folders = store::DesktopClient::Copies::forAccount(server, user).folders();
        const QFileInfo info(path);
        core::LocalViewLibrary::Query query;
        query.serverPath = core::LocalViewLibrary::serverPathFor(path, folders);
        query.name = info.fileName();
        query.size = info.size();
        if (const auto captured = core::LocalFiles::captureTime(path))
            query.capturedAt = double(captured->toSecsSinceEpoch());
        return core::LocalViewLibrary::find(databasePath, query, core::LocalViewLibrary::journalFileId(path, folders));
    }).then(this, [this, generation](const core::LocalViewLibrary::Result &result) {
        if (generation != m_generation || result.fileId == 0)
            return;
        setLibrary(result.fileId, core::LocalViewLibrary::matchName(result.match));
    });
}

bool LocalViewerModel::rotateWithoutAsking() const
{
    return QSettings().value(u"localViewer/rotateWithoutAsking"_s, false).toBool();
}

void LocalViewerModel::setRotateWithoutAsking(bool on)
{
    if (on == rotateWithoutAsking())
        return;
    QSettings().setValue(u"localViewer/rotateWithoutAsking"_s, on);
    Q_EMIT rotationChanged();
}

void LocalViewerModel::rotate(bool clockwise)
{
    if (m_path.isEmpty() || m_rotating || !m_canRotateInPlace)
        return;
    m_rotating = true;
    Q_EMIT rotationChanged();
    const QString path = m_path;
    QtConcurrent::run([path, clockwise] {
        QString error;
        const bool ok = core::LocalViewRotate::rotateInPlace(path, clockwise, &error);
        return std::pair{ok, error};
    }).then(this, [this, path](const std::pair<bool, QString> &result) {
        m_rotating = false;
        if (result.first && path == m_path) {
            ++m_revision;
            // Width and height swap; a new Exif block may have changed the size (the server check).
            const QString current = m_path;
            QtConcurrent::run([current] { return core::LocalFiles::fileInfo(current); }).then(this, [this, current](const QVariantMap &info) {
                if (current != m_path)
                    return;
                m_info = info;
                Q_EMIT infoChanged();
            });
            recheck();
        }
        Q_EMIT rotationChanged();
        Q_EMIT rotated(result.first, result.second);
    });
}

void LocalViewerModel::saveRotatedCopy(const QVariant &target, int quarterTurns)
{
    const QString targetPath = target.typeId() == QMetaType::QUrl ? target.toUrl().toLocalFile() : core::LocalFiles::localPath(target.toString());
    if (m_path.isEmpty() || targetPath.isEmpty() || m_rotating)
        return;
    m_rotating = true;
    Q_EMIT rotationChanged();
    const QString source = m_path;
    QtConcurrent::run([source, targetPath, quarterTurns] {
        QString error;
        const bool ok = core::LocalViewRotate::saveRotatedCopy(source, targetPath, quarterTurns, &error);
        return std::pair{ok, error};
    }).then(this, [this, targetPath](const std::pair<bool, QString> &result) {
        m_rotating = false;
        Q_EMIT rotationChanged();
        Q_EMIT copySaved(result.first, targetPath, result.second);
    });
}

QUrl LocalViewerModel::rotatedCopyUrl() const
{
    if (m_path.isEmpty())
        return {};
    const QFileInfo info(m_path);
    QString suffix = info.suffix();
    const QString lower = suffix.toLower();
    if (lower != u"jpg" && lower != u"jpeg" && lower != u"png" && lower != u"webp" && lower != u"tif" && lower != u"tiff")
        suffix = u"jpg"_s;
    const QDir folder = info.absoluteDir();
    QString name = tr("%1 (rotated).%2").arg(info.completeBaseName(), suffix);
    for (int n = 2; QFileInfo::exists(folder.filePath(name)); ++n)
        name = tr("%1 (rotated %3).%2").arg(info.completeBaseName(), suffix).arg(n);
    return QUrl::fromLocalFile(folder.filePath(name));
}

QVariantMap LocalViewerModel::state() const
{
    return {{u"path"_s, m_path},
            {u"index"_s, index()},
            {u"count"_s, count()},
            {u"files"_s, m_files},
            {u"livePath"_s, m_livePath},
            {u"libraryFileId"_s, m_libraryFileId},
            {u"libraryMatch"_s, m_libraryMatch},
            {u"presence"_s, m_presence},
            {u"canRotateInPlace"_s, m_canRotateInPlace},
            {u"revision"_s, m_revision},
            {u"width"_s, m_info.value(u"width"_s)},
            {u"height"_s, m_info.value(u"height"_s)}};
}

} // namespace ncp::ui
