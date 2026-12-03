// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Uploads that come from outside the app's own Upload command (SPEC-2026-11-27 §8.4, SPEC §6.4, §4.8): the file
// manager's actions, "Send to", files dropped on the window and `--upload` on the command line. Unless "Upload without
// asking" is on, they wait for the Upload dialog (account, destination folder, optional album); the QML singleton
// `UploadRouter` hands the dialog one request at a time. The upload itself is `Uploads` (the transfers list).

#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariant>

#include <deque>

namespace ncp::core {

class AppModel;
class Uploads;

class CaptureUploadRouter : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool uploadWithoutAsking READ uploadWithoutAsking WRITE setUploadWithoutAsking NOTIFY settingsChanged)
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY pendingChanged)

public:
    CaptureUploadRouter(AppModel *app, Uploads *uploads, QObject *parent = nullptr);

    bool uploadWithoutAsking() const;
    void setUploadWithoutAsking(bool on);
    int pendingCount() const { return int(m_pending.size()); }

    /// Files or folders (paths or `file:` URLs) to upload; `albumId` (an own album) or `albumName` (created when
    /// missing) and `folder` preselect the dialog's choices (or are used as they are without asking).
    Q_INVOKABLE void request(const QVariantList &pathsOrUrls, const QString &albumId = {}, const QString &albumName = {},
                             const QString &folder = {});
    void requestPaths(const QStringList &paths, const QString &albumName, const QString &folder);

    /// The next request for the dialog: `paths`, `count`, `photos`, `videos`, `bytes`, `names` (up to three),
    /// `albumId`, `albumName`, `folder` (preselected or the last one used with this account, else the upload folder).
    /// Empty when there is none.
    Q_INVOKABLE QVariantMap takeRequest();
    /// The dialog's answer. `albumId` an existing own album, or `newAlbumName` one to create. Returns the files queued.
    Q_INVOKABLE int send(const QVariantList &paths, const QString &folder, const QString &albumId, const QString &newAlbumName);

    /// The folder last chosen for an account (empty: none yet).
    Q_INVOKABLE QString lastFolder(const QString &accountId) const;

    /// Counts what a request would upload (pure, for tests): files, photos, videos, bytes.
    struct Summary
    {
        int count = 0, photos = 0, videos = 0;
        qint64 bytes = 0;
        QStringList names;
    };
    static Summary summarize(const QStringList &pathsOrUrls);

Q_SIGNALS:
    void settingsChanged();
    void pendingChanged();
    /// A request waits for the dialog.
    void dialogRequested();

private:
    struct Request
    {
        QStringList paths;
        QString albumId;
        QString albumName;
        QString folder;
        Summary summary;
    };
    QString defaultFolder() const;

    QPointer<AppModel> m_app;
    QPointer<Uploads> m_uploads;
    std::deque<Request> m_pending;
};

} // namespace ncp::core
