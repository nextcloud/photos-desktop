// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The edit recipes of one account (SPEC §7.15): the local copy, optimistic saves and reverts that the sync worker sends
// to the server, the pull on sync completion (at most every few minutes) and when a photo is viewed, the edited
// renditions the grid and the viewer show (rendered from the server's previews, cached on disk by recipe digest),
// Copy/Paste Edits, Image ▸ Rotate, and the edit written into a file (EDIT-FORMAT §6). Lives on the GUI thread.
// Ported in spirit from photos-apple: PhotosMedia/Editing/EditLibrary.swift, PhotosCore/SessionModel+Edits.swift.

#pragma once

#include "EditRecipe.h"
#include "EditPresets.h"
#include "media/ImagePipeline.h"
#include "model/Model.h"
#include "net/Client.h"

#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QSizeF>
#include <QThread>
#include <QVariant>

#include <memory>

namespace ncp::store {
class AccountStore;
}

namespace ncp::edit {

class RecipeSync;
class Renditions;

class EditLibrary : public QObject
{
    Q_OBJECT
    /// Grows with every change of any recipe (bindings of edited pictures depend on it).
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY clipboardChanged)
    /// A file is being rendered or written (Save as Copy, Apply Edits to the File).
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    /// edit2: the built-in and the user's presets (EDIT-FORMAT §5), and batch application of a look.
    Q_PROPERTY(ncp::edit::EditPresets *presets READ presets CONSTANT)

public:
    EditLibrary(QString databasePath, net::ServerConnection connection, QString cacheDirectory, media::ImagePipeline *pipeline,
                QObject *parent = nullptr);
    ~EditLibrary() override;

    /// Starts the sync worker and reads what changed on the server.
    void start();
    void shutdown();

    int revision() const { return m_revision; }
    EditPresets *presets() const { return m_presets; }
    bool canPaste() const { return m_clipboard.has_value(); }
    bool busy() const { return m_busy > 0; }

    /// The photo's recipe (the one this version can read); nothing for an unedited photo.
    std::optional<EditRecipe> recipe(FileId fileId) const;
    /// Saves an edit: the views show it at once, the server gets it with the next push.
    void save(FileId fileId, EditRecipe recipe);
    std::optional<MediaItem> item(FileId fileId) const;
    /// The photo's original picture can be decoded by this platform and rendered (not a video).
    bool isEditable(FileId fileId) const;

    Q_INVOKABLE bool hasEdit(qint64 fileId) const;
    /// The recipe was written by a newer version of the app: the original is shown and the editor must ask first.
    Q_INVOKABLE bool isNewerFormat(qint64 fileId) const;
    /// The size the edited picture has on a picture of `width` × `height` (the viewer's aspect).
    Q_INVOKABLE QSizeF editedSize(qint64 fileId, double width, double height) const;
    Q_INVOKABLE void revert(qint64 fileId);
    Q_INVOKABLE bool hasLook(qint64 fileId) const;
    Q_INVOKABLE void copyEdits(qint64 fileId);
    /// Copy Edits from the editor (the recipe being edited).
    void copyLook(const EditRecipe &recipe);
    std::optional<EditRecipe> clipboard() const { return m_clipboard; }
    /// Copy Edits' look on these photos; returns how many changed.
    Q_INVOKABLE int pasteEdits(const QVariantList &fileIds);
    /// Image ▸ Rotate: a quarter turn written as a recipe (EDIT-FORMAT §8).
    Q_INVOKABLE void rotate(const QVariantList &fileIds, bool clockwise);
    /// The edited picture as a new file next to the original (`<name> (edited).jpg`).
    Q_INVOKABLE void saveAsCopy(qint64 fileId);
    /// The edited picture written into the file, the original kept as a labelled version, the recipe deleted (§6).
    Q_INVOKABLE void applyToFile(qint64 fileId);
    Q_INVOKABLE bool canApplyToFile(qint64 fileId) const;
    /// Puts the version labelled "Original (Nextcloud Photos)" back as the file.
    Q_INVOKABLE void restoreOriginal(qint64 fileId);
    /// Reads the recipes on the server now (`force`: even when the folder's ETag did not change).
    Q_INVOKABLE void refresh(bool force = false);
    /// edit2: the photo's Live Photo effect (live, loop, bounce, longExposure): how the viewer plays its motion.
    Q_INVOKABLE QString liveEffect(qint64 fileId) const;
    /// The recipe as JSON (diagnostics, automation).
    Q_INVOKABLE QString recipeJson(qint64 fileId) const;

    /// A photo is shown: pull when the last pull is more than a minute old.
    void noteViewed(FileId fileId);
    /// The library sync finished: push, and pull when the last pull is a few minutes old.
    void syncFinished();

Q_SIGNALS:
    void changed();
    void recipeChanged(qint64 fileId);
    void clipboardChanged();
    void busyChanged();
    void message(const QString &text);
    /// A file was written on the server (the library sync should pick it up).
    void filesChanged();
    // To the worker
    void pushRequested();
    void pullRequested(bool force);

private:
    void reload(const QList<FileId> &fileIds);
    void notify(const QList<FileId> &fileIds);
    void renderFile(FileId fileId, bool replace);
    void setBusy(int delta);

    QString m_databasePath;
    net::ServerConnection m_connection;
    QString m_cacheDirectory;
    QPointer<media::ImagePipeline> m_pipeline;
    std::unique_ptr<store::AccountStore> m_store;
    std::shared_ptr<Renditions> m_renditions;
    QThread m_thread;
    RecipeSync *m_sync = nullptr;
    /// Recipes of a newer format, by file (shown as the original).
    QSet<FileId> m_newer;
    std::optional<EditRecipe> m_clipboard;
    QElapsedTimer m_lastPull;
    int m_revision = 0;
    int m_busy = 0;
    EditPresets *m_presets = nullptr; // edit2
};

/// The recipes the pipeline renders with (thread-safe), and the disk cache of renditions.
class Renditions : public media::RenditionHook
{
public:
    explicit Renditions(QString cacheDirectory);
    void set(FileId fileId, const std::optional<EditRecipe> &recipe);
    std::shared_ptr<const EditRecipe> get(FileId fileId) const;

    QString tag(FileId fileId) const override;
    QImage cachedRendition(const media::ImageKey &key) const override;
    QImage render(const media::ImageKey &key, const QImage &preview) const override;
    QString path(const media::ImageKey &key, const QString &digest) const;

private:
    QString m_directory;
    mutable QMutex m_mutex;
    QHash<FileId, std::shared_ptr<const EditRecipe>> m_recipes;
    QHash<FileId, QString> m_tags;
};

} // namespace ncp::edit
