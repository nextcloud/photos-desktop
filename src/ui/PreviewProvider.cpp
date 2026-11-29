// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PreviewProvider.h"
#include "domain/TileDecode.h"

#include "core/AppModel.h"
#include "media/Decoders.h"
#include "media/ImagePipeline.h"

#include <QFont>
#include <QPainter>
#include <QPointer>
#include <QQuickTextureFactory>
#include <QThreadPool>
#include <QUrlQuery>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
class PhotoImageResponse : public QQuickImageResponse
{
public:
    void finish(const QImage &image, const QString &error = {})
    {
        if (m_done)
            return;
        m_done = true;
        m_image = image;
        m_error = error;
        Q_EMIT finished();
    }
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_error; }
    void cancel() override
    {
        m_done = true;
        Q_EMIT finished();
    }

    QMetaObject::Connection loaded, failed;

private:
    QImage m_image;
    QString m_error;
    bool m_done = false;
};
} // namespace

PreviewProvider::PreviewProvider(core::AppModel *app)
    : m_app(app)
{
}

QQuickImageResponse *PreviewProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    auto *response = new PhotoImageResponse;
    const QString path = id.section(u'?', 0, 0);
    const QUrlQuery query(id.section(u'?', 1));
    media::ImageKey key;
    key.fileId = path.section(u'/', 0, 0).toLongLong();
    key.bucket = path.section(u'/', 1, 1).toInt();
    key.etag = query.queryItemValue(u"etag"_s, QUrl::FullyDecoded);
    key.mimeType = query.queryItemValue(u"mime"_s, QUrl::FullyDecoded);
    key.path = query.queryItemValue(u"path"_s, QUrl::FullyDecoded);
    key.hasPreview = query.queryItemValue(u"nopreview"_s) != u"1";
    key.edit = query.queryItemValue(u"edit"_s); // Editing (D5)
    if (key.bucket <= 0)
        key.bucket = 256;
    // memory-perf: an Image's `sourceSize` is honoured: decoded to cover it (in steps), not to the bucket's size. One
    // side given: that side is filled. A memory card of 860 × 510 px got a 1024 × 768 decode and texture.
    if (requestedSize.width() > 0 && requestedSize.height() > 0)
        key.box = QSize(domain::TileDecode::step(requestedSize.width()), domain::TileDecode::step(requestedSize.height()));
    else if (requestedSize.width() > 0 || requestedSize.height() > 0)
        key.side = domain::TileDecode::step(std::max(requestedSize.width(), requestedSize.height()));
    // At least the bucket's size: the plain decode (one entry in the memory cache, not two).
    if (std::min(key.box.width(), key.box.height()) >= key.bucket || key.side >= key.bucket) {
        key.box = QSize();
        key.side = 0;
    }
    // The provider is called on a loader thread; the pipeline lives on the GUI thread's session.
    QMetaObject::invokeMethod(
        m_app,
        [app = m_app, response, guard = QPointer<QQuickImageResponse>(response), key] {
            // The view may have cancelled and deleted the response before this runs (cards scrolled away, a page left).
            if (!guard)
                return;
            core::Session *session = app ? app->session() : nullptr;
            if (!session) {
                response->finish({}, u"No account"_s);
                return;
            }
            auto *pipeline = session->pipeline();
            const QImage cached = pipeline->cached(key);
            if (!cached.isNull()) {
                response->finish(cached);
                return;
            }
            const QString cacheKey = key.cacheKey();
            response->loaded = QObject::connect(pipeline, &media::ImagePipeline::loaded, response,
                                                [response, pipeline, key, cacheKey](const QString &loaded) {
                                                    if (loaded == cacheKey)
                                                        response->finish(pipeline->cached(key));
                                                });
            response->failed = QObject::connect(pipeline, &media::ImagePipeline::failed, response,
                                                [response, cacheKey](const QString &failed, ncp::FileId, const QString &message) {
                                                    if (failed == cacheKey)
                                                        response->finish({}, message);
                                                });
            pipeline->request(key, 2);
        },
        Qt::QueuedConnection);
    return response;
}

GlyphProvider::GlyphProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QImage GlyphProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    bool ok = false;
    const uint codepoint = id.section(u'?', 0, 0).toUInt(&ok, 16);
    const int side = requestedSize.isValid() ? std::max(requestedSize.width(), requestedSize.height()) : 64;
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    if (ok) {
        QFont font(u"Segoe Fluent Icons"_s);
        font.setPixelSize(side);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setFont(font);
        painter.setPen(Qt::black);
        painter.drawText(QRect(0, 0, side, side), Qt::AlignCenter, QString::fromUcs4(reinterpret_cast<const char32_t *>(&codepoint), 1));
    }
    if (size)
        *size = image.size();
    return image;
}

QQuickImageResponse *LocalImageProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    auto *response = new PhotoImageResponse;
    const QString path = QUrl::fromPercentEncoding(id.section(u'?', 0, 0).toUtf8());
    const QUrlQuery query(id.section(u'?', 1));
    int max = query.queryItemValue(u"max"_s).toInt();
    if (max <= 0 && requestedSize.isValid())
        max = std::max(requestedSize.width(), requestedSize.height());
    QThreadPool::globalInstance()->start([response, path, max] {
        const QImage image = media::decodeFile(path, max);
        response->finish(image, image.isNull() ? u"The picture could not be read."_s : QString());
    });
    return response;
}

} // namespace ncp::ui
