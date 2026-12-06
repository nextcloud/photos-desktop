// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The sticker book for QML (Apple §15.8.2): the account's stickers, making one from a photo with the manual cut-out
// (or the system's segmentation where there is one), importing stickers made on Apple devices (PNG files or their
// sticker book folder), copying a sticker to the clipboard as a transparent PNG, saving and deleting.

#pragma once

#include "core/Session.h"
#include "core/StickerBook.h"
#include "SessionBound.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QRectF>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

class StickerBookModel : public QObject, public SessionBound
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
    // create-finish: a person's sticker pack (Apple §15.8.2, Apple "Make Sticker Pack"): the photos chosen by
    // `StickerSubjects::packPhotos`, cut out one after the other; each starts from a head-and-shoulders lasso around
    // the face where there is no automatic segmentation.
    Q_PROPERTY(QString packPerson READ packPerson NOTIFY packChanged)
    Q_PROPERTY(bool packActive READ packActive NOTIFY packChanged)
    Q_PROPERTY(bool packLoading READ packLoading NOTIFY packChanged)
    Q_PROPERTY(int packIndex READ packIndex NOTIFY packChanged)
    Q_PROPERTY(int packTotal READ packTotal NOTIFY packChanged)
    /// The photo of the pack being cut out (0 when none).
    Q_PROPERTY(qint64 packFileId READ packFileId NOTIFY packChanged)
    /// The stickers added to the pack in this run: [{id, source}].
    Q_PROPERTY(QVariantList packMade READ packMade NOTIFY packChanged)
    /// The lasso the current pack photo starts with (strokes JSON, see `StickerCutout::strokesFromJson`).
    Q_PROPERTY(QString packOutline READ packOutline NOTIFY packChanged)

public:
    explicit StickerBookModel(QObject *parent = nullptr);
    ~StickerBookModel() override;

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
    QString packPerson() const { return m_packPerson; }
    bool packActive() const { return !m_packPerson.isEmpty(); }
    bool packLoading() const { return m_packLoading; }
    int packIndex() const { return m_packIndex; }
    int packTotal() const { return int(m_packPhotos.size()); }
    qint64 packFileId() const;
    QVariantList packMade() const { return m_packMade; }
    QString packOutline() const;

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
    /// create-finish: starts a person's sticker pack (named people with Recognize's face boxes).
    Q_INVOKABLE void startPack(const QString &person);
    /// Goes on with the next photo of the pack without adding one; finishes after the last.
    Q_INVOKABLE void skipPackPhoto();
    Q_INVOKABLE void finishPack();

    struct PackPhoto
    {
        qint64 fileId = 0;
        QRectF face;
    };
    /// The photos of a person's pack with the face in each (worker thread; reads the account database).
    static std::vector<PackPhoto> packPhotos(const QString &databasePath, const QString &person);

Q_SIGNALS:
    void sessionChanged();
    void stickersChanged();
    void cutChanged();
    void cutPreviewChanged();
    void busyChanged();
    void added(const QString &id);
    void packChanged();
    /// The pack is done: how many stickers were added.
    void packFinished(const QString &person, int count);
    void failed(const QString &message);

private:
    std::unique_ptr<core::StickerBook> book() const;
    void loadCutPhoto();
    void showPackPhoto(int index);
    void autoMakePack();

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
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
    QString m_packPerson;
    bool m_packLoading = false;
    std::vector<PackPhoto> m_packPhotos;
    int m_packIndex = 0;
    QVariantList m_packMade;
};

} // namespace ncp::ui
