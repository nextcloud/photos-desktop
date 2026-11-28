// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TrashModel.h"

#include "core/AppModel.h"
#include "media/Decoders.h"

#include <QLoggingCategory>
#include <QQuickTextureFactory>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcTrash, "ncp.trash")

using namespace Qt::StringLiterals;

namespace ncp::ui {

TrashModel::TrashModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

void TrashModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

double TrashModel::totalSize() const
{
    double total = 0;
    for (const auto &item : m_items)
        total += double(item.size);
    return total;
}

int TrashModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant TrashModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_items.size()))
        return {};
    const auto &item = m_items[size_t(index.row())];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return item.name;
    case FileIdRole:
        return item.fileId;
    case LocationRole:
        return item.originalLocation.section(u'/', 0, -2);
    case DeletedAtRole:
        return item.deletedAt;
    case SizeRole:
        return double(item.size);
    case IsVideoRole:
        return item.isVideo();
    case PreviewRole:
        return item.hasPreview ? u"image://trash/%1/256"_s.arg(item.fileId) : QString();
    }
    return {};
}

QHash<int, QByteArray> TrashModel::roleNames() const
{
    return {{FileIdRole, "fileId"},     {NameRole, "name"},   {LocationRole, "location"}, {DeletedAtRole, "deletedAt"},
            {SizeRole, "size"},         {IsVideoRole, "isVideo"}, {PreviewRole, "preview"}};
}

void TrashModel::reload()
{
    const auto generation = ++m_generation;
    if (!m_session) {
        beginResetModel();
        m_items.clear();
        endResetModel();
        Q_EMIT countChanged();
        return;
    }
    m_loading = true;
    m_error.clear();
    Q_EMIT loadingChanged();
    const auto connection = m_session->connection();
    auto future = QtConcurrent::run([connection]() -> std::pair<std::vector<net::TrashItem>, QString> {
        try {
            return {net::Trashbin(connection).list(), {}};
        } catch (const net::NetworkError &error) {
            return {{}, error.description()};
        }
    });
    future.then(this, [this, generation](const std::pair<std::vector<net::TrashItem>, QString> &result) {
        if (generation != m_generation)
            return;
        m_loading = false;
        m_error = result.second;
        if (m_error.isEmpty()) {
            beginResetModel();
            m_items = result.first;
            endResetModel();
            Q_EMIT countChanged();
        }
        Q_EMIT loadingChanged();
    });
}

std::vector<net::TrashItem> TrashModel::itemsAt(const QVariantList &rows) const
{
    std::vector<net::TrashItem> result;
    for (const auto &row : rows) {
        const int r = row.toInt();
        if (r >= 0 && r < int(m_items.size()))
            result.push_back(m_items[size_t(r)]);
    }
    return result;
}

double TrashModel::sizeOf(const QVariantList &rows) const
{
    double total = 0;
    for (const auto &item : itemsAt(rows))
        total += double(item.size);
    return total;
}

void TrashModel::restore(const QVariantList &rows)
{
    run(Action::Restore, rows);
}

void TrashModel::deletePermanently(const QVariantList &rows)
{
    run(Action::Delete, rows);
}

void TrashModel::emptyTrash()
{
    run(Action::Empty, {});
}

void TrashModel::run(Action action, const QVariantList &rows)
{
    if (!m_session)
        return;
    const auto items = itemsAt(rows);
    if (action != Action::Empty && items.empty())
        return;
    // Shown as gone at once; the list is read again when the server is done.
    if (action != Action::Empty) {
        QSet<FileId> ids;
        for (const auto &item : items)
            ids.insert(item.fileId);
        beginResetModel();
        std::erase_if(m_items, [&](const net::TrashItem &item) { return ids.contains(item.fileId); });
        endResetModel();
    } else {
        beginResetModel();
        m_items.clear();
        endResetModel();
    }
    Q_EMIT countChanged();
    ++m_busy;
    Q_EMIT loadingChanged();
    const auto connection = m_session->connection();
    auto future = QtConcurrent::run([connection, items, action]() -> std::pair<int, QString> {
        const net::Trashbin trash(connection);
        int done = 0;
        try {
            if (action == Action::Empty) {
                trash.empty();
                return {1, {}};
            }
            for (const auto &item : items) {
                if (action == Action::Restore)
                    trash.restore(item);
                else
                    trash.remove(item);
                ++done;
            }
        } catch (const net::NetworkError &error) {
            return {done, error.description()};
        }
        return {done, {}};
    });
    future.then(this, [this, action](const std::pair<int, QString> &result) {
        --m_busy;
        if (!result.second.isEmpty())
            Q_EMIT finished(tr("Couldn't finish: %1").arg(result.second));
        else if (action == Action::Restore)
            Q_EMIT finished(tr("Restored %n item(s).", nullptr, result.first));
        else if (action == Action::Delete)
            Q_EMIT finished(tr("Deleted %n item(s) permanently.", nullptr, result.first));
        else
            Q_EMIT finished(tr("The trash bin is empty."));
        if (action == Action::Restore && m_session)
            m_session->syncNow(); // the restored files come back into the library
        reload();
    });
}

// MARK: - Previews

namespace {
class TrashImageResponse : public QQuickImageResponse
{
public:
    void finish(const QImage &image, const QString &error)
    {
        m_image = image;
        m_error = error;
        Q_EMIT finished();
    }
    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_error; }

private:
    QImage m_image;
    QString m_error;
};
} // namespace

TrashImageProvider::TrashImageProvider(core::AppModel *app)
    : m_app(app)
{
}

QQuickImageResponse *TrashImageProvider::requestImageResponse(const QString &id, const QSize &)
{
    auto *response = new TrashImageResponse;
    const FileId fileId = id.section(u'/', 0, 0).toLongLong();
    const int size = std::clamp(id.section(u'/', 1, 1).toInt(), 64, 1024);
    // The account lives on the GUI thread; the request runs on the pool.
    QMetaObject::invokeMethod(m_app, [app = m_app, response, fileId, size] {
        core::Session *session = app ? app->session() : nullptr;
        if (!session) {
            response->finish({}, u"No account"_s);
            return;
        }
        const auto connection = session->connection();
        QThreadPool::globalInstance()->start([response, connection, fileId, size] {
            try {
                net::Request request;
                request.url = net::Trashbin(connection).previewUrl(fileId, size);
                request.headers = connection.standardHeaders();
                request.header("Accept", "image/*");
                const auto reply = net::HttpClient::forCurrentThread().send(request);
                if (!reply.isSuccess()) {
                    response->finish({}, u"No preview (%1)"_s.arg(reply.status));
                    return;
                }
                response->finish(media::decodeData(reply.data, size), {});
            } catch (const net::NetworkError &error) {
                response->finish({}, error.description());
            }
        });
    });
    return response;
}

} // namespace ncp::ui
