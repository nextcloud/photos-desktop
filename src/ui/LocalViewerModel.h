// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The local viewer's model (SPEC-2026-11-27 §8.5): a local file and its neighbours in the folder, what the file says
// about itself, moving it to the trash, and whether it is on the user's Nextcloud already ("On your Nextcloud ✓" or
// Upload / Add to album). Folder listing, EXIF and the server check run off the GUI thread; the first picture never
// waits for them.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QStringList>
#include <QVariantMap>

namespace ncp::ui {

class LocalViewerModel : public QObject, public SessionBound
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
    // win-shell: Live Photo pairs, rotate, "Show in Library" (SPEC-2026-11-27 §8.5).
    /// The motion half of a Live Photo next to the still (empty: not a Live Photo).
    Q_PROPERTY(QString livePath READ livePath NOTIFY liveChanged)
    /// The photo in the account's library (0: not found there).
    Q_PROPERTY(qint64 libraryFileId READ libraryFileId NOTIFY libraryChanged)
    /// How it was found: "journal", "path", "name-size", "size-time", "server" (the presence check) or "".
    Q_PROPERTY(QString libraryMatch READ libraryMatch NOTIFY libraryChanged)
    /// The file can be turned losslessly in place (a JPEG that can be written); else Rotate saves a copy.
    Q_PROPERTY(bool canRotateInPlace READ canRotateInPlace NOTIFY rotationChanged)
    Q_PROPERTY(bool rotating READ rotating NOTIFY rotationChanged)
    /// Changes when the file was rewritten (the picture is decoded again).
    Q_PROPERTY(int revision READ revision NOTIFY rotationChanged)
    /// Rotating in place without asking first (the user ticked "Don't ask again").
    Q_PROPERTY(bool rotateWithoutAsking READ rotateWithoutAsking WRITE setRotateWithoutAsking NOTIFY rotationChanged)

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

    // win-shell
    QString livePath() const { return m_livePath; }
    qint64 libraryFileId() const { return m_libraryFileId; }
    QString libraryMatch() const { return m_libraryMatch; }
    bool canRotateInPlace() const { return m_canRotateInPlace; }
    bool rotating() const { return m_rotating; }
    int revision() const { return m_revision; }
    bool rotateWithoutAsking() const;
    void setRotateWithoutAsking(bool on);
    /// Turns the file by a quarter turn, losslessly in place (JPEG); `rotated` tells how it went.
    Q_INVOKABLE void rotate(bool clockwise);
    /// Saves the picture turned by `quarterTurns` clockwise quarter turns to `target` (a path or `file:` URL).
    Q_INVOKABLE void saveRotatedCopy(const QVariant &target, int quarterTurns);
    /// A name for a rotated copy next to the file (`IMG_1 (rotated).jpg`, JPEG for formats the app cannot write).
    Q_INVOKABLE QUrl rotatedCopyUrl() const;
    /// What the viewer knows, for the automation hook.
    Q_INVOKABLE QVariantMap state() const;

Q_SIGNALS:
    void pathChanged();
    void filesChanged();
    void infoChanged();
    void presenceChanged();
    void sessionChanged();
    /// The folder has no photo left (the last one was moved to the trash).
    void emptied();
    void liveChanged(); // win-shell
    void libraryChanged();
    void rotationChanged();
    void rotated(bool ok, const QString &error);
    void copySaved(bool ok, const QString &path, const QString &error);

private:
    void load();
    void setPresence(int presence, qint64 fileId = 0);

    QString m_path;
    QStringList m_files;
    QVariantMap m_info;
    int m_presence = Unknown;
    qint64 m_remoteFileId = 0;
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QPointer<QObject> m_uploads;
    quint64 m_generation = 0;
    QString m_listedFolder;
    // win-shell
    void findLive();
    void findInLibrary();
    void setLibrary(qint64 fileId, const QString &match);
    QString m_livePath;
    qint64 m_libraryFileId = 0;
    QString m_libraryMatch;
    bool m_canRotateInPlace = false;
    bool m_rotating = false;
    int m_revision = 0;
};

} // namespace ncp::ui
