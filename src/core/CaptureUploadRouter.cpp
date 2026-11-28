// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CaptureUploadRouter.h"

#include "AppModel.h"
#include "LocalFiles.h"
#include "Session.h"
#include "Uploads.h"

#include <QFileInfo>
#include <QSettings>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {
const QString withoutAskingKey = u"upload/withoutAsking"_s;
QString lastFolderKey(const QString &accountId)
{
    // Account ids hold a URL; QSettings keys must not contain '/'.
    return u"upload/lastFolder/"_s + QString::fromLatin1(accountId.toUtf8().toBase64(QByteArray::Base64UrlEncoding));
}
} // namespace

CaptureUploadRouter::CaptureUploadRouter(AppModel *app, Uploads *uploads, QObject *parent)
    : QObject(parent)
    , m_app(app)
    , m_uploads(uploads)
{
}

bool CaptureUploadRouter::uploadWithoutAsking() const
{
    return QSettings().value(withoutAskingKey, false).toBool();
}

void CaptureUploadRouter::setUploadWithoutAsking(bool on)
{
    if (on == uploadWithoutAsking())
        return;
    QSettings().setValue(withoutAskingKey, on);
    Q_EMIT settingsChanged();
}

QString CaptureUploadRouter::lastFolder(const QString &accountId) const
{
    return QSettings().value(lastFolderKey(accountId)).toString();
}

QString CaptureUploadRouter::defaultFolder() const
{
    Session *session = m_app ? m_app->session() : nullptr;
    if (!session)
        return u"/Photos"_s;
    const QString last = lastFolder(session->accountId());
    if (!last.isEmpty())
        return last;
    const QString location = session->features().userConfig.photosLocation;
    return location.isEmpty() ? u"/Photos"_s : location;
}

CaptureUploadRouter::Summary CaptureUploadRouter::summarize(const QStringList &pathsOrUrls)
{
    Summary summary;
    for (const auto &source : LocalFiles::expandForUpload(pathsOrUrls)) {
        const QFileInfo info(source.path);
        ++summary.count;
        if (LocalFiles::isVideo(info.fileName()))
            ++summary.videos;
        else
            ++summary.photos;
        summary.bytes += info.size();
        if (summary.names.size() < 3)
            summary.names.append(info.fileName());
    }
    return summary;
}

void CaptureUploadRouter::request(const QVariantList &pathsOrUrls, const QString &albumId, const QString &albumName,
                                  const QString &folder)
{
    QStringList paths;
    for (const auto &value : pathsOrUrls)
        paths.append(value.typeId() == QMetaType::QUrl ? value.toUrl().toString() : value.toString());
    if (uploadWithoutAsking() && m_uploads) {
        // As before the dialog existed: the upload folder (or the given one) and the album.
        if (!albumName.isEmpty() && albumId.isEmpty())
            m_uploads->uploadToAlbumNamed(paths, albumName, folder);
        else
            m_uploads->upload(pathsOrUrls, albumId, folder);
        return;
    }
    Request request{paths, albumId, albumName, folder, summarize(paths)};
    if (request.summary.count == 0) {
        // Uploads says "There are no photos or videos to upload."
        if (m_uploads)
            m_uploads->upload(pathsOrUrls, albumId, folder);
        return;
    }
    m_pending.push_back(std::move(request));
    Q_EMIT pendingChanged();
    Q_EMIT dialogRequested();
}

void CaptureUploadRouter::requestPaths(const QStringList &paths, const QString &albumName, const QString &folder)
{
    QVariantList list;
    for (const auto &path : paths)
        list.append(path);
    request(list, {}, albumName, folder);
}

QVariantMap CaptureUploadRouter::takeRequest()
{
    if (m_pending.empty())
        return {};
    Request request = std::move(m_pending.front());
    m_pending.pop_front();
    Q_EMIT pendingChanged();
    QVariantList paths;
    for (const auto &path : request.paths)
        paths.append(path);
    return {{u"paths"_s, paths},
            {u"count"_s, request.summary.count},
            {u"photos"_s, request.summary.photos},
            {u"videos"_s, request.summary.videos},
            {u"bytes"_s, double(request.summary.bytes)},
            {u"names"_s, request.summary.names},
            {u"albumId"_s, request.albumId},
            {u"albumName"_s, request.albumName},
            {u"folder"_s, request.folder.isEmpty() ? defaultFolder() : request.folder}};
}

int CaptureUploadRouter::send(const QVariantList &paths, const QString &folder, const QString &albumId,
                              const QString &newAlbumName)
{
    if (!m_uploads)
        return 0;
    if (Session *session = m_app ? m_app->session() : nullptr; session && !folder.isEmpty())
        QSettings().setValue(lastFolderKey(session->accountId()), folder);
    if (!newAlbumName.trimmed().isEmpty()) {
        QStringList list;
        for (const auto &path : paths)
            list.append(path.toString());
        return m_uploads->uploadToAlbumNamed(list, newAlbumName.trimmed(), folder);
    }
    return m_uploads->upload(paths, albumId, folder);
}

} // namespace ncp::core
