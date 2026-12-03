// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Edit presets (SPEC §7.15, EDIT-FORMAT §5): the built-in looks and the user's own, which live in one file in the
// user's files (`/.nextcloud-photos/edit-presets.json`) and so are shared with the Apple app. Removed presets stay as
// markers; two devices are merged preset by preset (the later `updatedAt`, to the millisecond, wins). Also applies a
// look to many photos at once with progress (batch).
// Ported from photos-apple: PhotosMedia/Editing/EditPresets.swift (EditPreset, EditPresetFile, EditPresetLibrary).

#pragma once

#include "EditRecipe.h"
#include "model/Model.h"
#include "net/Client.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

namespace ncp::edit {

class EditLibrary;

struct EditPreset
{
    QString id;
    QString name;
    /// The look (no geometry, Live effect, removed objects or original).
    EditRecipe recipe;
    QDateTime updatedAt;
    bool deleted = false;
    /// False for a preset this version cannot show (its recipe is of a newer format, or broken): it is not listed,
    /// but kept, merged and written back exactly as it was read.
    bool readable = true;
    /// The preset's JSON as it was read: keys of other apps stay when the file is written again (EDIT-FORMAT §7.4).
    QJsonObject source;

    bool isBuiltIn() const { return id.startsWith(u"builtin."); }
    bool operator==(const EditPreset &other) const
    {
        return id == other.id && name == other.name && updatedAt == other.updatedAt && deleted == other.deleted &&
               readable == other.readable && recipe == other.recipe && (readable || source == other.source);
    }
};

/// The file format and the merge rule (EDIT-FORMAT §5).
struct EditPresetFile
{
    static inline const QString format = QStringLiteral("nextcloud-photos-edit-presets");
    static constexpr int version = 1;

    struct Contents
    {
        std::vector<EditPreset> presets;
        /// The file's JSON (its other keys stay when it is written again).
        QJsonObject root;
        /// The file is of a newer version than this one writes: it must never be overwritten (EDIT-FORMAT §3.1).
        bool newerVersion = false;
    };
    /// A preset file; nothing when it is not one. A newer version is reported as such, without presets.
    static std::optional<Contents> read(const QByteArray &json);
    /// The presets of a file; nothing when it is not a preset file this version reads.
    static std::optional<std::vector<EditPreset>> decode(const QByteArray &json);
    /// The file; `base` is the file as the server has it, whose other keys (and the presets' own) are kept.
    static QByteArray encode(const std::vector<EditPreset> &presets, const QJsonObject &base = {});
    /// Both lists as one: for each id the later change wins, a removal too; oldest first.
    static std::vector<EditPreset> merge(const std::vector<EditPreset> &local, const std::vector<EditPreset> &remote);
    /// Dates with milliseconds, UTC.
    static QString formatDate(const QDateTime &date);
    /// Now, to the millisecond the file keeps.
    static QDateTime now();
    /// The built-in presets (EditPresets.swift BuiltIn), ids `builtin.<name>`.
    static std::vector<EditPreset> builtIn();
};

class EditPresets : public QObject
{
    Q_OBJECT
    /// Built-in presets first, then the user's (newest first): {id, name, builtIn}.
    Q_PROPERTY(QVariantList presets READ presetList NOTIFY presetsChanged)
    Q_PROPERTY(bool batchRunning READ batchRunning NOTIFY batchChanged)
    Q_PROPERTY(int batchDone READ batchDone NOTIFY batchChanged)
    Q_PROPERTY(int batchTotal READ batchTotal NOTIFY batchChanged)

public:
    /// `stateFile`: where this device keeps the presets, the server's ETag and whether changes wait to be sent.
    EditPresets(net::ServerConnection connection, QString stateFile, EditLibrary *library, QObject *parent = nullptr);
    ~EditPresets() override;

    static QString serverPath() { return QStringLiteral("/.nextcloud-photos/edit-presets.json"); }

    std::vector<EditPreset> userPresets() const;
    std::optional<EditPreset> preset(const QString &id) const;
    QVariantList presetList() const;
    /// The name shown for a preset (built-ins in the user's language).
    Q_INVOKABLE QString displayName(const QString &id) const;

    /// Saves `look` as a new preset named `name`; returns its id.
    QString save(const QString &name, const EditRecipe &look);
    Q_INVOKABLE void rename(const QString &id, const QString &name);
    Q_INVOKABLE void remove(const QString &id);
    /// Compares with the server's file: sends local changes, takes the other devices'.
    Q_INVOKABLE void sync();

    /// Applies a preset's look to photos (their crop, turns and removed objects stay), a few per event-loop turn.
    Q_INVOKABLE void applyToPhotos(const QString &presetId, const QVariantList &fileIds);
    Q_INVOKABLE void cancelBatch();
    bool batchRunning() const { return !m_batch.empty(); }
    int batchDone() const { return m_batchDone; }
    int batchTotal() const { return m_batchTotal; }

Q_SIGNALS:
    void presetsChanged();
    void batchChanged();
    void batchFinished(int count);

private:
    void changed();
    void persist() const;
    void load();
    void batchStep();

    net::ServerConnection m_connection;
    QString m_stateFile;
    QPointer<EditLibrary> m_library;
    std::vector<EditPreset> m_presets;
    QString m_serverEtag;
    /// The server's file as last read (its unknown keys are written back).
    QJsonObject m_serverRoot;
    /// The server's file is of a newer version: local changes stay here and are not sent.
    bool m_serverNewer = false;
    bool m_pending = false;
    bool m_syncing = false;
    bool m_syncAgain = false;

    std::vector<FileId> m_batch;
    EditRecipe m_batchLook;
    int m_batchDone = 0;
    int m_batchTotal = 0;
    int m_batchChanged = 0;
    QTimer m_batchTimer;
};

} // namespace ncp::edit
