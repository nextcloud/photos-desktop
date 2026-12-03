// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Edit in…" (SPEC-2026-11-27 §7.1 row §15.2; Apple §15.2 "Edit With"): the photo editors installed on this computer
// (Linux: GIMP, darktable, RawTherapee, Krita from their .desktop files or the PATH; Windows: Photoshop, Affinity
// Photo, GIMP, darktable, RawTherapee, Krita from the registry's App Paths; macOS: the same apps in /Applications),
// plus the system's default app. The original is downloaded into a private temporary folder and opened in the editor;
// the file is watched (once a second; a save counts when the file changed and then stayed the same for a second, which
// covers apps that save in steps or swap in a temporary file) and each save is uploaded as a new version of the photo
// (PUT to the same path with `If-Match`, so the file id stays), or as a copy `<name> (edited).<ext>` beside it when the
// user chose copies, the photo changed on the server (412), it is read-only, or the editor saved another format. Done
// stops watching and removes the local copy; leftovers are removed at the next start.
// Ported in spirit from photos-apple: PhotosAppUI/Shell/EditWith.swift (Mac only there).

#pragma once

#include "Session.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariant>

#include <optional>
#include <vector>

namespace ncp::core {

/// An editor that can open a file.
struct ExternalEditor
{
    QString id;
    QString name;
    /// The program and its arguments; `%f` stands for the file.
    QString program;
    QStringList arguments;
    bool operator==(const ExternalEditor &) const = default;
};

namespace CullEditorDiscovery {
/// The editors this app knows on this platform that are installed, by name.
std::vector<ExternalEditor> installed();
/// An editor from a Linux .desktop file's contents (nothing when it is hidden or has no Exec).
std::optional<ExternalEditor> fromDesktopEntry(const QString &id, const QString &contents);
/// The arguments of a desktop entry's `Exec` (quoting rules of the Desktop Entry spec; field codes `%f %F %u %U`
/// become `%f`, the others are dropped).
QStringList splitExec(const QString &exec);
/// The arguments with `%f` replaced by the file (appended when there is no `%f`).
QStringList arguments(const ExternalEditor &editor, const QString &file);
/// `<name> (edited).<ext>`, then `<name> (edited 2).<ext>` … for `attempt` 1, 2 ….
QString copyName(const QString &name, const QString &extension, int attempt);
/// A folder only this user can use: created with mode 0700 when missing; false when it is a link or not a folder,
/// belongs to someone else, or others can write to it (its mode is narrowed to 0700 when others could only read it).
bool makePrivateFolder(const QString &path);
/// The private folder the copies being edited go into (empty when there is none): `nextcloud-photos-edit` in
/// $XDG_RUNTIME_DIR on Linux, in the user's temporary folder on macOS and Windows.
QString privateRoot();
/// Whether a file an editor saved beside the photo is uploaded: photos, not sidecars (.xmp, .pp3) or videos.
bool isExport(const QString &fileName);
} // namespace CullEditorDiscovery

class CullEditors : public QObject
{
    Q_OBJECT

public:
    static CullEditors *of(Session *session);

    /// [{id, name}], the system's default app first.
    QVariantList editors() const;
    /// [{fileId, name, editor, state, savedAt, copy}] of the photos open in other apps.
    QVariantList sessions() const;
    bool saveAsCopy() const;
    void setSaveAsCopy(bool copy);

    /// Downloads the original and opens it in the editor (`system` for the default app; `none` only watches, for
    /// tests and the automation hook).
    void edit(FileId fileId, const QString &editorId);
    /// The local copy of an open photo (empty when none).
    QString localPath(FileId fileId) const;
    /// Stops watching and removes the local copy.
    void done(FileId fileId);

Q_SIGNALS:
    void sessionsChanged();
    /// A banner ("Saved “IMG_1.jpg” to your Nextcloud as a new version.").
    void message(const QString &text);

private:
    explicit CullEditors(Session *session);
    struct EditSession
    {
        FileId fileId = 0;
        QString name;
        QString serverPath;
        QString localPath;
        QString editorName;
        /// The ETag to send with `If-Match` (the download's, then the last upload's), with quotes.
        QString etag;
        bool canWrite = true;
        /// After the first copy, later saves update it.
        QString copyPath;
        QString copyEtag;
        QDateTime started;
        // Watching
        qint64 seenSize = -1;
        QDateTime seenTime;
        qint64 changedAtMs = 0;
        qint64 uploadedSize = -1;
        QDateTime uploadedTime;
        bool uploading = false;
        /// Files saved beside it in other formats, by name: the version last tried and the copy it went to.
        struct Export
        {
            qint64 size = -1;
            QDateTime time;
            QString path;
            QString etag;
        };
        QHash<QString, Export> exports;
        QString state;
        QDateTime savedAt;
    };
    void launch(const EditSession &session, const QString &editorId);
    void watch();
    void upload(EditSession &session, const QString &file, bool otherFormat);
    QString folderFor(FileId fileId) const;
    EditSession *find(FileId fileId);

    QPointer<Session> m_session;
    std::vector<EditSession> m_sessions;
    std::vector<ExternalEditor> m_editors;
    QTimer m_timer;
    QString m_root;
};

} // namespace ncp::core
