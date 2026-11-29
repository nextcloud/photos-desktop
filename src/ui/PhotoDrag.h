// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Dragging photos out of the grid or the viewer into a file manager or another app, as files (SPEC §8.7). Photos
// already on this computer — the desktop client's copy, an offline file, a cached original — are offered directly, a
// copy whose name differs as a hard link under the photo's name; the others (at most 50) are downloaded:
//   - Windows (win-shell): as virtual files. When a photo is not here yet, the drag carries a `FileGroupDescriptorW`
//     and `FileContents` (through ShellWinDrag's converter on Qt's own data object), so Explorer pulls each original
//     only when it is dropped — nothing is downloaded for a drag that is cancelled.
//   - macOS and Linux: file URLs; the downloads start with the drag and the drop (the first time the target asks for
//     the URLs) waits for them with progress.
// Beyond 50 the app suggests Export…. `describe` builds the same data without dragging (automation, tests).

#pragma once

#include "core/Session.h"
#include "domain/ShellDragOut.h"

#include <QMimeData>
#include <QObject>
#include <QQmlEngine>
#include <QQuickItem>

#include <functional>
#include <vector>

namespace ncp::ui {

/// File URLs whose files may still be on their way: the drop (the first time the target asks for the URLs) waits
/// for them. On Windows also the virtual files of the drag (win-shell).
class PromisedFilesMimeData : public QMimeData
{
    Q_OBJECT
public:
    /// Blocks with a local event loop until the files are there (or the wait was given up).
    std::function<void()> waitForFiles;

    // win-shell: virtual files (Windows). `entries` are the files; `fetch(i)` returns a local file with the data of
    // entry i, downloading it first (blocking with a local event loop); empty when that failed.
    std::vector<domain::ShellDragOut::Entry> entries;
    std::function<QString(int)> fetch;

protected:
    QVariant retrieveData(const QString &mimeType, QMetaType type) const override;
};

class PhotoDrag : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool preparing READ preparing NOTIFY progressChanged)
    Q_PROPERTY(int prepared READ prepared NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)

public:
    /// Photos that are not on this computer yet that one drag may download.
    static constexpr int maxDownloads = 50;
    /// The MIME type that marks drags of the app's own photos (so dropping them back does not upload them again).
    static inline const QString itemsMimeType = QStringLiteral("application/x-nextcloud-photos-items");
    /// win-shell: the MIME type that stands for the virtual files of a drag (Windows; ShellWinDrag converts it).
    static inline const QString virtualFilesMimeType = QStringLiteral("application/x-nextcloud-photos-virtual-files");

    explicit PhotoDrag(QObject *parent = nullptr);

    bool preparing() const { return m_preparing; }
    int prepared() const { return m_prepared; }
    int total() const { return m_total; }

    /// Starts a drag of these items from `source` (the grid, the viewer). Returns false (and says why with `message`)
    /// when it cannot start.
    Q_INVOKABLE bool start(QQuickItem *source, ncp::core::Session *session, const QVariantList &fileIds);
    /// win-shell: drags local files (the local viewer's file) as they are.
    Q_INVOKABLE bool startLocal(QQuickItem *source, const QStringList &paths);
    /// win-shell: what a drag of these items would carry, without dragging or downloading: `mode` ("files" or
    /// "virtual"), `formats`, `urls`, `names`, `direct`, `downloads`, `descriptorBytes` (virtual files) — or `error`.
    /// `mode` forces "virtual" or "files" (to check the other platform's data); empty: this platform's choice.
    Q_INVOKABLE QVariantMap describe(ncp::core::Session *session, const QVariantList &fileIds, const QString &mode = {});

    /// A free name in `folder` for `name` (`IMG_1.jpg`, `IMG_1 (2).jpg`…), also avoiding `taken`.
    static QString freeName(const QString &folder, const QString &name, const QStringList &taken);
    /// win-shell: whether this platform drags photos that are not here yet as virtual files.
    static bool platformUsesVirtualFiles();

Q_SIGNALS:
    void progressChanged();
    void message(const QString &text);

private:
    struct Prepared
    {
        PromisedFilesMimeData *mime = nullptr;
        bool virtualFiles = false;
        int downloads = 0;
        QString error;
    };
    /// Builds the drag's data. `dryRun`: nothing is created on disk and nothing downloads.
    Prepared prepare(core::Session *session, const QVariantList &fileIds, bool virtualFiles, bool dryRun);
    /// Downloads one entry of a virtual-files drag into `folder` (blocking with a local event loop).
    QString fetchVirtual(const net::ServerConnection &connection, const domain::ShellDragOut::Entry &entry, const QString &folder,
                         int index, int count);
    void setProgress(bool preparing, int prepared, int total);

    bool m_preparing = false;
    int m_prepared = 0;
    int m_total = 0;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
