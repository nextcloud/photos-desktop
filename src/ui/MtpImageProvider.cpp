// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MtpImageProvider.h"

#include "backup/MtpBackend.h"

#include <QUrl>
#include <QUrlQuery>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
class MtpImageResponse : public QQuickImageResponse
{
public:
    void finish(const QImage &image)
    {
        m_image = image;
        Q_EMIT finished();
    }
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_image.isNull() ? u"No thumbnail."_s : QString(); }

private:
    QImage m_image;
};
} // namespace

MtpImageProvider::MtpImageProvider()
{
    m_pool.setMaxThreadCount(1);
}

QQuickImageResponse *MtpImageProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    auto *response = new MtpImageResponse;
    const QString path = id.section(u'?', 0, 0);
    const QString deviceId = QUrl::fromPercentEncoding(path.section(u'/', 0, 0).toUtf8());
    backup::MtpFile file;
    file.path = QUrl::fromPercentEncoding(path.section(u'/', 1).toUtf8());
    const QUrlQuery query(id.section(u'?', 1));
    file.objectId = query.queryItemValue(u"object"_s, QUrl::FullyDecoded);
    file.size = query.queryItemValue(u"size"_s).toLongLong();
    int max = query.queryItemValue(u"max"_s).toInt();
    if (max <= 0 && requestedSize.isValid())
        max = std::max(requestedSize.width(), requestedSize.height());
    m_pool.start([response, deviceId, file, max] {
        QImage image;
        const auto device = backup::MtpBackend::known(deviceId);
        if (auto *backend = backup::MtpBackend::instance(); backend && device)
            image = backend->thumbnail(*device, file, max > 0 ? max : 256);
        response->finish(image);
    });
    return response;
}

} // namespace ncp::ui
