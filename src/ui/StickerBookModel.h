// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The sticker book for QML (SPEC §15.8.2): the account's stickers, making one from a photo with the manual cut-out
// (or the system's segmentation where there is one), importing stickers made on Apple devices (PNG files or their
// sticker book folder), copying a sticker to the clipboard as a transparent PNG, saving and deleting.

#pragma once

#include "core/Session.h"
#include "core/StickerBook.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

class StickerBookModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// [{id, source (file URL), pack, style, width, height, created}], packs first, then newest first.
    Q_PROPERTY(QVariantList stickers READ stickers NOTIFY stickersChanged)
    Q_PROPERTY(int count READ count NOTIFY stickersChanged)
    Q_PROPERTY(bool segmentationAvailable READ segmentationAvailable CONSTANT)
    Q_PROPERTY(QString segmentationNote READ segmentationNote CONSTANT)
    /// The cut-out being made: the photo, and the sticker as it would come out.
    Q_PROPERTY(qint64 cutFileId READ cutFileId WRITE setCutFileId NOTIFY cutChanged)
    Q_PROPERTY(QString cutPhotoSource READ cutPhotoSource NOTIFY cutChanged)
    Q_PROPERTY(double cutPhotoAspect READ cutPhotoAspect NOTIFY cutChanged)
    Q_PROPERTY(QString cutPreview READ cutPreview NOTIFY cutPreviewChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit StickerBookModel(QObject *parent = nullptr);
    ~StickerBookModel() override;

    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QVariantList stickers() const { return m_stickers; }
    int count() const { return int(m_stickers.size()); }
    bool segmentationAvailable() const;
    QString segmentationNote() const;
    qint64 cutFileId() const { return m_cutFileId; }
    void setCutFileId(qint64 fileId);
    QString cutPhotoSource() const;
    double cutPhotoAspect() const { return m_cutAspect; }
    QString cutPreview() const { return m_cutPreview; }
    bool busy() const { return m_busy; }

    Q_INVOKABLE void reload();
    /// Updates the preview of the cut-out from strokes (JSON, see `StickerCutout::strokesFromJson`).
    Q_INVOKABLE void previewCut(const QString &strokesJson, const QString &style);
    /// Cuts the subject out automatically (only where `segmentationAvailable`).
    Q_INVOKABLE void autoCut(const QString &style);
    /// Adds the cut-out to the book (`added` with its id).
    Q_INVOKABLE void addCut(const QString &strokesJson, const QString &style);
    Q_INVOKABLE int importUrls(const QList<QUrl> &urls);
    Q_INVOKABLE void remove(const QString &id);
    /// Puts the sticker on the clipboard as a transparent PNG (and as an image).
    Q_INVOKABLE bool copy(const QString &id);
    Q_INVOKABLE bool copyCut();
    Q_INVOKABLE bool saveTo(const QString &id, const QUrl &folderUrl);
    Q_INVOKABLE QString directory() const;

Q_SIGNALS:
    void sessionChanged();
    void stickersChanged();
    void cutChanged();
    void cutPreviewChanged();
    void busyChanged();
    void added(const QString &id);
    void failed(const QString &message);

private:
    std::unique_ptr<core::StickerBook> book() const;
    void loadCutPhoto();

    QPointer<core::Session> m_session;
    QVariantList m_stickers;
    qint64 m_cutFileId = 0;
    double m_cutAspect = 1;
    QImage m_cutPhoto;
    QImage m_cutImage;
    QString m_cutPreview;
    bool m_busy = false;
    quint64 m_generation = 0;
    QString m_pendingStrokes;
    QString m_pendingStyle;
};

} // namespace ncp::ui
