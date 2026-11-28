// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The local viewer's model (SPEC §8.5): a local file and its neighbours in the folder, what the file says about itself,
// moving it to the trash, and whether it is on the user's Nextcloud already ("On your Nextcloud ✓" or Upload / Add to
// album). Folder listing, EXIF and the server check run off the GUI thread; the first picture never waits for them.

#pragma once

#include "core/Session.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QStringList>
#include <QVariantMap>

namespace ncp::ui {

class LocalViewerModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(QStringList files READ files NOTIFY filesChanged)
    Q_PROPERTY(int index READ index NOTIFY filesChanged)
    Q_PROPERTY(int count READ count NOTIFY filesChanged)
    Q_PROPERTY(QVariantMap info READ info NOTIFY infoChanged)
    Q_PROPERTY(bool isVideo READ isVideo NOTIFY pathChanged)
    Q_PROPERTY(int presence READ presence NOTIFY presenceChanged)
    Q_PROPERTY(qint64 remoteFileId READ remoteFileId NOTIFY presenceChanged)
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// The `Uploads` singleton: a finished upload of this file turns the badge into "On your Nextcloud".
    Q_PROPERTY(QObject *uploads READ uploads WRITE setUploads NOTIFY sessionChanged)

public:
    enum Presence { Unknown, Checking, OnServer, NotOnServer, NoAccount, CheckFailed, Uploading };
    Q_ENUM(Presence)

    explicit LocalViewerModel(QObject *parent = nullptr);

    QString path() const { return m_path; }
    void setPath(const QString &path);
    QStringList files() const { return m_files; }
    int index() const { return int(m_files.indexOf(m_path)); }
    int count() const { return int(m_files.size()); }
    QVariantMap info() const { return m_info; }
    bool isVideo() const;
    int presence() const { return m_presence; }
    qint64 remoteFileId() const { return m_remoteFileId; }
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QObject *uploads() const { return m_uploads; }
    void setUploads(QObject *uploads);

    Q_INVOKABLE void next();
    Q_INVOKABLE void previous();
    Q_INVOKABLE void first();
    Q_INVOKABLE void last();
    /// Moves the file to the trash / recycle bin and shows the next one; false when that failed.
    Q_INVOKABLE bool trash();
    Q_INVOKABLE void recheck();
    /// `image://local/…` for the current file, decoded with the longer side at most `maxPixels` (0: full size).
    Q_INVOKABLE QString imageSource(int maxPixels) const;
    Q_INVOKABLE QUrl fileUrl() const;

Q_SIGNALS:
    void pathChanged();
    void filesChanged();
    void infoChanged();
    void presenceChanged();
    void sessionChanged();
    /// The folder has no photo left (the last one was moved to the trash).
    void emptied();

private:
    void load();
    void setPresence(int presence, qint64 fileId = 0);

    QString m_path;
    QStringList m_files;
    QVariantMap m_info;
    int m_presence = Unknown;
    qint64 m_remoteFileId = 0;
    QPointer<core::Session> m_session;
    QPointer<QObject> m_uploads;
    quint64 m_generation = 0;
    QString m_listedFolder;
};

} // namespace ncp::ui
