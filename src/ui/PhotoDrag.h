// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Dragging photos out of the grid into a file manager or another app, as files (SPEC §8.7). Originals already on this
// computer (the cached originals) are offered directly, under their own names; the others (at most 50) are downloaded
// into a folder of the cache while the drag runs, and the drop waits for them with progress. Beyond 50 the app suggests
// Export….
//
// Windows: the target is delayed rendering with virtual files (`CFSTR_FILEDESCRIPTORW` + `CFSTR_FILECONTENTS` through
// an own `IDataObject`, so Explorer pulls each original only when it is dropped, without a temporary copy). That needs
// a COM data object Qt's QDrag cannot carry and is not built yet; Windows uses the path below for now.

#pragma once

#include "core/Session.h"

#include <QMimeData>
#include <QObject>
#include <QQmlEngine>
#include <QQuickItem>

#include <functional>

namespace ncp::ui {

/// File URLs whose files may still be on their way: the drop (the first time the target asks for the URLs) waits
/// for them.
class PromisedFilesMimeData : public QMimeData
{
    Q_OBJECT
public:
    /// Blocks with a local event loop until the files are there (or the wait was given up).
    std::function<void()> waitForFiles;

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

    explicit PhotoDrag(QObject *parent = nullptr);

    bool preparing() const { return m_preparing; }
    int prepared() const { return m_prepared; }
    int total() const { return m_total; }

    /// Starts a drag of these items from `source` (the grid). Returns false (and says why with `message`) when it
    /// cannot start.
    Q_INVOKABLE bool start(QQuickItem *source, ncp::core::Session *session, const QVariantList &fileIds);

    /// A free name in `folder` for `name` (`IMG_1.jpg`, `IMG_1 (2).jpg`…), also avoiding `taken`.
    static QString freeName(const QString &folder, const QString &name, const QStringList &taken);

Q_SIGNALS:
    void progressChanged();
    void message(const QString &text);

private:
    bool m_preparing = false;
    int m_prepared = 0;
    int m_total = 0;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
