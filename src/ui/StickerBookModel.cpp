// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "StickerBookModel.h"

#include "CollageImageLoader.h"
#include "CollageImageStore.h"
#include "Models.h"
#include "domain/StickerSubjects.h"
#include "store/AccountStore.h"

#include <QBuffer>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QMimeData>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcStickerPack, "ncp.ui.stickerpack")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
constexpr int cutBucket = 2048;

void putOnClipboard(const QImage &image)
{
    auto *mime = new QMimeData;
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    mime->setData(u"image/png"_s, png);
    mime->setImageData(image);
    QGuiApplication::clipboard()->setMimeData(mime);
}
} // namespace

StickerBookModel::StickerBookModel(QObject *parent)
    : QObject(parent)
{
}

StickerBookModel::~StickerBookModel()
{
    CollageImageStore::remove(m_cutPreview);
}

void StickerBookModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    CollageImageStore::installFor(this);
    Q_EMIT sessionChanged();
    reload();
    loadCutPhoto();
}

QString StickerBookModel::directory() const
{
    return m_session ? m_session->dataDirectory() + u"/stickers"_s : QString();
}

std::unique_ptr<core::StickerBook> StickerBookModel::book() const
{
    if (!m_session)
        return {};
    return std::make_unique<core::StickerBook>(directory());
}

bool StickerBookModel::segmentationAvailable() const
{
    return core::StickerSegmenter::isAvailable();
}

QString StickerBookModel::segmentationNote() const
{
    return core::StickerSegmenter::unavailableReason();
}

void StickerBookModel::reload()
{
    m_stickers.clear();
    if (auto stickerBook = book()) {
        auto list = stickerBook->load();
        // People's packs first (in the order their newest sticker was made), then the others, newest first.
        std::stable_sort(list.begin(), list.end(),
                         [](const core::Sticker &a, const core::Sticker &b) { return !a.pack.isEmpty() && b.pack.isEmpty(); });
        for (const auto &sticker : list) {
            m_stickers.append(QVariantMap{{u"id"_s, sticker.id.toString(QUuid::WithoutBraces)},
                                          {u"source"_s, QUrl::fromLocalFile(stickerBook->path(sticker)).toString()},
                                          {u"pack"_s, sticker.pack},
                                          {u"style"_s, sticker.style},
                                          {u"width"_s, sticker.width},
                                          {u"height"_s, sticker.height},
                                          {u"created"_s, sticker.createdAt}});
        }
    }
    Q_EMIT stickersChanged();
}

void StickerBookModel::setCutFileId(qint64 fileId)
{
    if (fileId == m_cutFileId)
        return;
    m_cutFileId = fileId;
    m_cutPhoto = {};
    m_cutImage = {};
    CollageImageStore::remove(m_cutPreview);
    m_cutPreview.clear();
    Q_EMIT cutPreviewChanged();
    Q_EMIT cutChanged();
    loadCutPhoto();
}

QString StickerBookModel::cutPhotoSource() const
{
    if (!m_session || m_cutFileId <= 0)
        return {};
    const auto item = m_session->store().anyItem(m_cutFileId);
    if (!item)
        return {};
    return previewUrl(item->fileId, item->etag, 1024, item->mimeType, item->isCollectionChild() ? item->path : QString(),
                      item->hasPreview, m_session->pipeline()->renditionTag(item->fileId));
}

void StickerBookModel::loadCutPhoto()
{
    if (!m_session || m_cutFileId <= 0)
        return;
    if (const auto item = m_session->store().anyItem(m_cutFileId)) {
        const int width = item->width.value_or(0);
        const int height = item->height.value_or(0);
        m_cutAspect = width > 0 && height > 0 ? double(width) / height : 1.0;
    }
    Q_EMIT cutChanged();
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<StickerBookModel> self(this);
    const qint64 wanted = m_cutFileId;
    CollageImageLoader::load(m_session, {wanted}, cutBucket, [self, wanted](const QHash<qint64, QImage> &images) {
        if (!self || self->m_cutFileId != wanted)
            return;
        self->m_cutPhoto = images.value(wanted);
        if (!self->m_cutPhoto.isNull())
            self->m_cutAspect = double(self->m_cutPhoto.width()) / std::max(1, self->m_cutPhoto.height());
        self->m_busy = false;
        Q_EMIT self->busyChanged();
        Q_EMIT self->cutChanged();
        // create-finish: by value — previewCut clears the pending strokes it would otherwise be reading.
        if (!self->m_pendingStrokes.isEmpty()) {
            const QString strokes = self->m_pendingStrokes;
            const QString style = self->m_pendingStyle;
            self->previewCut(strokes, style);
        }
    });
}

void StickerBookModel::previewCut(const QString &strokesJson, const QString &style)
{
    if (m_cutPhoto.isNull()) {
        m_pendingStrokes = strokesJson;
        m_pendingStyle = style;
        return;
    }
    m_pendingStrokes.clear();
    const quint64 generation = ++m_generation;
    const auto strokes = core::StickerCutout::strokesFromJson(QJsonDocument::fromJson(strokesJson.toUtf8()).array());
    QtConcurrent::run([photo = m_cutPhoto, strokes, style] {
        return core::StickerCutout::make(photo, core::StickerCutout::mask(photo.size(), strokes), style);
    }).then(this, [this, generation](const QImage &image) {
        if (generation != m_generation)
            return;
        m_cutImage = image;
        if (image.isNull()) {
            CollageImageStore::remove(m_cutPreview);
            m_cutPreview.clear();
        } else {
            m_cutPreview = CollageImageStore::put(image, u"sticker"_s, m_cutPreview);
        }
        Q_EMIT cutPreviewChanged();
    });
}

void StickerBookModel::autoCut(const QString &style)
{
    if (!segmentationAvailable() || m_cutPhoto.isNull())
        return;
    const QImage subject = core::StickerSegmenter::segment(m_cutPhoto);
    m_cutImage = core::StickerCutout::make(m_cutPhoto, subject, style);
    if (!m_cutImage.isNull())
        m_cutPreview = CollageImageStore::put(m_cutImage, u"sticker"_s, m_cutPreview);
    Q_EMIT cutPreviewChanged();
}

void StickerBookModel::addCut(const QString &strokesJson, const QString &requestedStyle)
{
    const QString style = core::StickerCutout::styles().contains(requestedStyle) ? requestedStyle : u"outline"_s;
    if (m_cutPhoto.isNull() || !m_session)
        return;
    const auto strokes = core::StickerCutout::strokesFromJson(QJsonDocument::fromJson(strokesJson.toUtf8()).array());
    const QImage image = strokes.empty() && !m_cutImage.isNull()
                             ? m_cutImage
                             : core::StickerCutout::make(m_cutPhoto, core::StickerCutout::mask(m_cutPhoto.size(), strokes), style);
    if (image.isNull()) {
        Q_EMIT failed(tr("Draw around the part of the photo the sticker should show."));
        return;
    }
    auto stickerBook = book();
    const auto sticker = stickerBook->add(image, m_cutFileId, m_packPerson, style);
    if (!sticker) {
        Q_EMIT failed(tr("The sticker couldn't be saved."));
        return;
    }
    reload();
    Q_EMIT added(sticker->id.toString(QUuid::WithoutBraces));
    // create-finish: in a pack, on to the next photo.
    if (packActive()) {
        m_packMade.append(QVariantMap{{u"id"_s, sticker->id.toString(QUuid::WithoutBraces)},
                                      {u"source"_s, QUrl::fromLocalFile(stickerBook->path(*sticker)).toString()}});
        showPackPhoto(m_packIndex + 1);
    }
}

int StickerBookModel::importUrls(const QList<QUrl> &urls)
{
    auto stickerBook = book();
    if (!stickerBook)
        return 0;
    QStringList paths;
    for (const auto &url : urls)
        paths.append(url.isLocalFile() ? url.toLocalFile() : url.toString());
    const int count = stickerBook->importPaths(paths);
    reload();
    return count;
}

void StickerBookModel::remove(const QString &id)
{
    if (auto stickerBook = book()) {
        stickerBook->remove({QUuid::fromString(id)});
        reload();
    }
}

bool StickerBookModel::copy(const QString &id)
{
    auto stickerBook = book();
    if (!stickerBook)
        return false;
    for (const auto &sticker : stickerBook->load()) {
        if (sticker.id == QUuid::fromString(id)) {
            const QImage image(stickerBook->path(sticker));
            if (image.isNull())
                return false;
            putOnClipboard(image);
            return true;
        }
    }
    return false;
}

bool StickerBookModel::copyCut()
{
    if (m_cutImage.isNull())
        return false;
    putOnClipboard(m_cutImage);
    return true;
}

bool StickerBookModel::saveTo(const QString &id, const QUrl &folderUrl)
{
    auto stickerBook = book();
    if (!stickerBook)
        return false;
    const QString folder = folderUrl.isLocalFile() ? folderUrl.toLocalFile() : folderUrl.toString();
    for (const auto &sticker : stickerBook->load()) {
        if (sticker.id == QUuid::fromString(id)) {
            const QString name = tr("Sticker %1.png").arg(sticker.createdAt.toLocalTime().toString(u"yyyy-MM-dd HH.mm.ss"_s));
            return QFile::copy(stickerBook->path(sticker), QDir(folder).filePath(name));
        }
    }
    return false;
}

// MARK: create-finish — a person's sticker pack

std::vector<StickerBookModel::PackPhoto> StickerBookModel::packPhotos(const QString &databasePath, const QString &person)
{
    std::vector<PackPhoto> result;
    try {
        store::AccountStore reader(databasePath, store::Database::Mode::ReadOnly);
        QHash<qint64, QRectF> faces;
        auto s = reader.db().prepare(u"SELECT fileId, box FROM personItem WHERE person = ? AND box IS NOT NULL"_s);
        s.bind(1, person);
        while (s.step()) {
            // Recognize's box as the store keeps it: [x, y, width, height] in fractions of the picture.
            const auto box = QJsonDocument::fromJson(s.text(1).toUtf8()).array();
            if (box.size() != 4)
                continue;
            const QRectF face(box[0].toDouble(), box[1].toDouble(), box[2].toDouble(), box[3].toDouble());
            const qint64 id = s.int64(0);
            // A person can be found twice in one photo (mirror, poster): the larger face counts.
            if (face.isValid() && face.width() > faces.value(id).width())
                faces.insert(id, face);
        }
        std::vector<MediaItem> items;
        for (auto it = faces.cbegin(); it != faces.cend(); ++it) {
            if (const auto item = reader.anyItem(it.key()))
                items.push_back(*item);
        }
        for (const auto id : domain::StickerSubjects::packPhotos(items, faces))
            result.push_back({id, faces.value(id)});
    } catch (const store::SqlError &error) {
        qCWarning(lcStickerPack) << error.message();
    }
    return result;
}

void StickerBookModel::startPack(const QString &person)
{
    if (!m_session || person.trimmed().isEmpty())
        return;
    m_packPerson = person;
    m_packPhotos.clear();
    m_packMade.clear();
    m_packIndex = 0;
    m_packLoading = true;
    Q_EMIT packChanged();
    QtConcurrent::run([path = m_session->databasePath(), person] { return packPhotos(path, person); })
        .then(this, [this, person](const std::vector<PackPhoto> &photos) {
            if (m_packPerson != person)
                return;
            m_packLoading = false;
            m_packPhotos = photos;
            qCInfo(lcStickerPack) << "pack of" << person << ":" << photos.size() << "photos";
            if (photos.empty()) {
                Q_EMIT packChanged();
                Q_EMIT failed(tr("No photo of %1 shows the face large enough for a sticker.").arg(person));
                finishPack();
                return;
            }
            if (segmentationAvailable()) {
                autoMakePack();
                return;
            }
            showPackPhoto(0);
        });
}

qint64 StickerBookModel::packFileId() const
{
    return m_packIndex >= 0 && size_t(m_packIndex) < m_packPhotos.size() ? m_packPhotos[size_t(m_packIndex)].fileId : 0;
}

QString StickerBookModel::packOutline() const
{
    if (m_packIndex < 0 || size_t(m_packIndex) >= m_packPhotos.size())
        return u"[]"_s;
    const auto &photo = m_packPhotos[size_t(m_packIndex)];
    double aspect = 1;
    if (m_session) {
        if (const auto item = m_session->store().anyItem(photo.fileId); item && item->width.value_or(0) > 0 && item->height.value_or(0) > 0)
            aspect = double(*item->width) / *item->height;
    }
    QJsonArray points;
    for (const auto &point : domain::StickerSubjects::portraitOutline(photo.face, aspect))
        points.append(QJsonArray{point.x(), point.y()});
    const QJsonArray strokes{QJsonObject{{u"kind"_s, u"lasso"_s}, {u"width"_s, 0.04}, {u"points"_s, points}}};
    return QString::fromUtf8(QJsonDocument(strokes).toJson(QJsonDocument::Compact));
}

void StickerBookModel::showPackPhoto(int index)
{
    if (size_t(index) >= m_packPhotos.size()) {
        finishPack();
        return;
    }
    m_packIndex = index;
    Q_EMIT packChanged();
}

void StickerBookModel::skipPackPhoto()
{
    if (packActive())
        showPackPhoto(m_packIndex + 1);
}

void StickerBookModel::finishPack()
{
    if (!packActive())
        return;
    const QString person = std::exchange(m_packPerson, QString());
    const int count = int(m_packMade.size());
    m_packPhotos.clear();
    m_packIndex = 0;
    m_packLoading = false;
    Q_EMIT packChanged();
    Q_EMIT packFinished(person, count);
}

void StickerBookModel::autoMakePack()
{
    // The system's segmentation (Windows AI): every photo of the pack at once, in the default style, as the Apple app
    // does; only the subject holding the face is kept where the segmentation tells subjects apart.
    std::vector<qint64> ids;
    for (const auto &photo : m_packPhotos)
        ids.push_back(photo.fileId);
    m_busy = true;
    Q_EMIT busyChanged();
    QPointer<StickerBookModel> self(this);
    const QString person = m_packPerson;
    CollageImageLoader::load(m_session, QList<qint64>(ids.begin(), ids.end()), cutBucket,
                             [self, person](const QHash<qint64, QImage> &images) {
                                 if (!self || self->m_packPerson != person)
                                     return;
                                 auto stickerBook = self->book();
                                 for (const auto &photo : self->m_packPhotos) {
                                     const QImage picture = images.value(photo.fileId);
                                     const QImage mask = picture.isNull() ? QImage() : core::StickerSegmenter::segment(picture);
                                     const QImage image = mask.isNull() ? QImage() : core::StickerCutout::make(picture, mask, u"outline"_s);
                                     if (image.isNull() || !stickerBook)
                                         continue;
                                     if (const auto sticker = stickerBook->add(image, photo.fileId, person, u"outline"_s)) {
                                         self->m_packMade.append(
                                             QVariantMap{{u"id"_s, sticker->id.toString(QUuid::WithoutBraces)},
                                                         {u"source"_s, QUrl::fromLocalFile(stickerBook->path(*sticker)).toString()}});
                                     }
                                 }
                                 self->m_busy = false;
                                 Q_EMIT self->busyChanged();
                                 self->reload();
                                 self->finishPack();
                             });
}

} // namespace ncp::ui
