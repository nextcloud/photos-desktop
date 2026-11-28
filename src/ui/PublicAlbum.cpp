// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PublicAlbum.h"

#include "core/AppModel.h"
#include "domain/DeepLink.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QQuickTextureFactory>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {

/// Pipelines of the public albums open now, by key (GUI thread only).
QHash<QString, QPointer<media::ImagePipeline>> &registry()
{
    static QHash<QString, QPointer<media::ImagePipeline>> map;
    return map;
}

class PublicImageResponse : public QQuickImageResponse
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

private:
    QImage m_image;
    QString m_error;
    bool m_done = false;
};

} // namespace

PublicAlbumModel::PublicAlbumModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

PublicAlbumModel::~PublicAlbumModel()
{
    if (!m_token.isEmpty())
        registry().remove(key());
}

void PublicAlbumModel::setLink(const QString &link)
{
    if (m_link == link)
        return;
    if (!m_token.isEmpty())
        registry().remove(key());
    m_link = link;
    const auto parsed = domain::PublicLink::parse(link);
    m_serverUrl = parsed ? parsed->first : QUrl();
    m_token = parsed ? parsed->second : QString();
    delete m_pipeline;
    m_pipeline = nullptr;
    if (parsed) {
        m_pipeline = new media::ImagePipeline(cacheDirectory(), net::PublicAlbumApi::connectionFor(m_serverUrl, m_token), this);
        m_pipeline->setProperty("publicToken", m_token);
        registry().insert(key(), m_pipeline);
    }
    beginResetModel();
    m_children.clear();
    m_album = {};
    endResetModel();
    Q_EMIT linkChanged();
    setState(Idle);
}

QString PublicAlbumModel::host() const
{
    QString host = m_serverUrl.host();
    if (m_serverUrl.port() > 0)
        host += u':' + QString::number(m_serverUrl.port());
    return host + (m_serverUrl.path() == u"/" ? QString() : m_serverUrl.path());
}

QString PublicAlbumModel::key() const
{
    return QString::fromLatin1(
        QCryptographicHash::hash((m_serverUrl.toString() + u'|' + m_token).toUtf8(), QCryptographicHash::Sha1).toHex().left(20));
}

QString PublicAlbumModel::cacheDirectory() const
{
    return core::AppModel::cacheRoot() + u"/public/"_s + key();
}

void PublicAlbumModel::setState(State state, const QString &error)
{
    m_state = state;
    m_error = error;
    Q_EMIT stateChanged();
}

void PublicAlbumModel::load()
{
    if (m_token.isEmpty()) {
        setState(Failed, tr("This is not a link to a public album."));
        return;
    }
    setState(Loading);
    const auto generation = ++m_generation;
    const QUrl server = m_serverUrl;
    const QString token = m_token;
    struct Result
    {
        Album album;
        std::vector<net::MediaParser::CollectionChild> children;
        QString error;
    };
    auto future = QtConcurrent::run([server, token]() -> Result {
        Result result;
        try {
            const net::PublicAlbumApi api(server, token);
            result.album = api.album();
            result.children = api.content();
            // Newest first, as the other grids.
            std::sort(result.children.begin(), result.children.end(), [](const auto &a, const auto &b) {
                return a.item.timestamp() != b.item.timestamp() ? a.item.timestamp() > b.item.timestamp()
                                                                : a.item.fileId > b.item.fileId;
            });
        } catch (const net::NetworkError &error) {
            result.error = error.kind() == net::NetworkError::Kind::NotFound
                               ? QCoreApplication::translate("PublicAlbumModel", "This album link does not exist or was removed.")
                               : error.description();
        }
        return result;
    });
    future.then(this, [this, generation](const Result &result) {
        if (generation != m_generation)
            return;
        if (!result.error.isEmpty()) {
            setState(Failed, result.error);
            return;
        }
        beginResetModel();
        m_album = result.album;
        m_children = result.children;
        endResetModel();
        setState(Ready);
    });
}

int PublicAlbumModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant PublicAlbumModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= count())
        return {};
    const auto &item = m_children[size_t(index.row())].item;
    switch (role) {
    case FileIdRole:
        return item.fileId;
    case NameRole:
        return item.name;
    case IsVideoRole:
        return item.kind == MediaKind::Video;
    case EtagRole:
        return item.etag;
    case TimestampRole:
        return item.timestamp();
    default:
        return {};
    }
}

QHash<int, QByteArray> PublicAlbumModel::roleNames() const
{
    return {{FileIdRole, "fileId"}, {NameRole, "name"}, {IsVideoRole, "isVideo"}, {EtagRole, "etag"},
            {TimestampRole, "timestamp"}};
}

QVariantMap PublicAlbumModel::get(int index) const
{
    if (index < 0 || index >= count())
        return {};
    const auto &item = m_children[size_t(index)].item;
    QVariantMap map{{u"fileId"_s, item.fileId},
                    {u"name"_s, item.name},
                    {u"isVideo"_s, item.kind == MediaKind::Video},
                    {u"timestamp"_s, item.timestamp()},
                    {u"size"_s, item.size}};
    if (item.width)
        map.insert(u"width"_s, *item.width);
    if (item.height)
        map.insert(u"height"_s, *item.height);
    return map;
}

QString PublicAlbumModel::previewSource(int index, int bucket) const
{
    if (index < 0 || index >= count())
        return {};
    const auto &item = m_children[size_t(index)].item;
    QUrlQuery query;
    query.addQueryItem(u"etag"_s, item.etag);
    query.addQueryItem(u"mime"_s, item.mimeType);
    return u"image://public/"_s + key() + u'/' + QString::number(item.fileId) + u'/' + QString::number(bucket) + u'?' +
           query.toString(QUrl::FullyEncoded);
}

void PublicAlbumModel::fetchOriginal(int index)
{
    if (index < 0 || index >= count())
        return;
    const auto child = m_children[size_t(index)];
    const QString target = cacheDirectory() + u"/originals/"_s + QString::number(child.item.fileId) + u'-' +
                           QFileInfo(child.item.name).fileName();
    if (QFileInfo::exists(target)) {
        Q_EMIT originalReady(index, target);
        return;
    }
    const QUrl server = m_serverUrl;
    const QString token = m_token;
    auto future = QtConcurrent::run([server, token, child, target]() -> QString {
        try {
            net::PublicAlbumApi(server, token).download(child.childName, target);
            return {};
        } catch (const net::NetworkError &error) {
            return error.description();
        }
    });
    future.then(this, [this, index, target](const QString &error) {
        if (error.isEmpty())
            Q_EMIT originalReady(index, target);
        else
            Q_EMIT originalFailed(index, error);
    });
}

void PublicAlbumModel::exportItems(const QVariantList &indices, const QString &folderOrUrl)
{
    const QString folder = folderOrUrl.startsWith(u"file:"_s) ? QUrl(folderOrUrl).toLocalFile() : folderOrUrl;
    std::vector<net::MediaParser::CollectionChild> children;
    if (indices.isEmpty()) {
        children = m_children;
    } else {
        for (const auto &value : indices) {
            const int i = value.toInt();
            if (i >= 0 && i < count())
                children.push_back(m_children[size_t(i)]);
        }
    }
    const QUrl server = m_serverUrl;
    const QString token = m_token;
    auto future = QtConcurrent::run([server, token, children, folder]() -> std::pair<int, QString> {
        const net::PublicAlbumApi api(server, token);
        int count = 0;
        for (const auto &child : children) {
            QString target = QDir(folder).filePath(child.item.name);
            const QFileInfo info(target);
            for (int n = 2; QFileInfo::exists(target); ++n)
                target = QDir(folder).filePath(info.completeBaseName() + u" (%1)."_s.arg(n) + info.suffix());
            try {
                api.download(child.childName, target);
            } catch (const net::NetworkError &error) {
                return {count, error.description()};
            }
            QFile file(target);
            if (file.open(QIODevice::ReadWrite))
                file.setFileTime(QDateTime::fromSecsSinceEpoch(qint64(child.item.timestamp())), QFileDevice::FileModificationTime);
            ++count;
        }
        return {count, {}};
    });
    future.then(this, [this, folder](const std::pair<int, QString> &result) {
        Q_EMIT exportFinished(result.first, folder, result.second);
    });
}

media::ImagePipeline *PublicAlbumModel::pipeline(const QString &key)
{
    return registry().value(key);
}

// MARK: - Image provider

QQuickImageResponse *PublicPreviewProvider::requestImageResponse(const QString &id, const QSize &)
{
    auto *response = new PublicImageResponse;
    const QString path = id.section(u'?', 0, 0);
    const QUrlQuery query(id.section(u'?', 1));
    const QString pipelineKey = path.section(u'/', 0, 0);
    media::ImageKey key;
    key.fileId = path.section(u'/', 1, 1).toLongLong();
    key.bucket = path.section(u'/', 2, 2).toInt();
    key.etag = query.queryItemValue(u"etag"_s, QUrl::FullyDecoded);
    key.mimeType = query.queryItemValue(u"mime"_s, QUrl::FullyDecoded);
    if (key.bucket <= 0)
        key.bucket = 256;
    // The provider runs on a loader thread; the pipelines live on the GUI thread.
    QMetaObject::invokeMethod(
        QCoreApplication::instance(),
        [response, key, pipelineKey]() mutable {
            auto *pipeline = PublicAlbumModel::pipeline(pipelineKey);
            if (!pipeline) {
                response->finish({}, u"No public album"_s);
                return;
            }
            key.publicToken = pipeline->property("publicToken").toString();
            const QImage cached = pipeline->cached(key);
            if (!cached.isNull()) {
                response->finish(cached);
                return;
            }
            const QString cacheKey = key.cacheKey();
            QObject::connect(pipeline, &media::ImagePipeline::loaded, response,
                             [response, pipeline, key, cacheKey](const QString &loaded) {
                                 if (loaded == cacheKey)
                                     response->finish(pipeline->cached(key));
                             });
            QObject::connect(pipeline, &media::ImagePipeline::failed, response,
                             [response, cacheKey](const QString &failed, ncp::FileId, const QString &message) {
                                 if (failed == cacheKey)
                                     response->finish({}, message);
                             });
            pipeline->request(key, 2);
        },
        Qt::QueuedConnection);
    return response;
}

} // namespace ncp::ui
