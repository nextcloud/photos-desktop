// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhoneUploadService.h"

#include "net/PhoneUploadShare.h"
#include "net/PhotosApi.h"
#include "store/Outbox.h"
#include "store/SyncEngine.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>
#include <QThread>
#include <QThreadPool>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcPhoneUpload, "ncp.phoneupload")

namespace ncp::core {

namespace {

struct Created
{
    net::PhoneUploadLink link;
    QString folder;
    QSet<qint64> existing;
    QString error;
};

struct Polled
{
    QList<qint64> fresh;
    std::vector<MediaItem> items;
    QHash<qint64, QString> paths;
    QString lastName;
    QString error;
};

bool publicUploadAllowed(const net::OcsClient &ocs)
{
    const auto data = ocs.request("GET", u"ocs/v2.php/cloud/capabilities"_s, QUrlQuery{{u"format"_s, u"json"_s}});
    const auto sharing = data.toObject().value(u"capabilities").toObject().value(u"files_sharing").toObject();
    const auto pub = sharing.value(u"public").toObject();
    // Older servers do not say: then the create call answers.
    if (!pub.contains(u"upload"))
        return pub.value(u"enabled").toBool(true);
    return pub.value(u"enabled").toBool(true) && pub.value(u"upload").toBool();
}

void deleteShare(const net::ServerConnection &connection, const QString &shareId, int waitMs)
{
    // Blocking with a bound (used while quitting): cancel the request when the server does not answer in time.
    auto cancel = std::make_shared<net::CancelToken>();
    cancel->setOutlivesShutdown(true); // sent while the app quits, when every other request is ended
    auto future = QtConcurrent::run([connection, shareId, cancel] {
        try {
            net::PhoneUploadShare::remove(net::OcsClient(connection, cancel), shareId);
        } catch (const std::exception &error) {
            qCInfo(lcPhoneUpload) << "could not delete the phone upload link:" << error.what();
        }
    });
    for (int waited = 0; !future.isFinished() && waited < waitMs; waited += 20)
        QThread::msleep(20);
    cancel->cancel();
    future.waitForFinished();
}

} // namespace

PhoneUploadService::PhoneUploadService(Session *session, QObject *parent) : QObject(parent), m_session(session)
{
    m_poll.setInterval(5000);
    connect(&m_poll, &QTimer::timeout, this, &PhoneUploadService::poll);
}

PhoneUploadService::~PhoneUploadService()
{
    if (!m_shareId.isEmpty() && m_session)
        deleteShare(m_session->connection(), m_shareId, 3000);
}

void PhoneUploadService::start(const QString &label)
{
    if (!m_session || m_creating || hasLink())
        return;
    m_creating = true;
    m_known.clear();
    m_added.clear();
    const auto connection = m_session->connection();
    const QString base = m_session->features().userConfig.photosLocation;
    const QString folder = net::PhoneUploadShare::folderFor(base, QDate::currentDate());
    const auto generation = ++m_generation;
    QtConcurrent::run([connection, folder, label]() -> Created {
        Created created;
        created.folder = folder;
        try {
            const net::OcsClient ocs(connection);
            if (!publicUploadAllowed(ocs)) {
                created.error = QCoreApplication::translate(
                    "PhoneUploadController", "Your Nextcloud does not allow uploads through public links.");
                return created;
            }
            const net::DavClient dav(connection);
            dav.mkcolRecursive(folder);
            for (const auto &arrival : net::PhoneUploadShare::list(dav, folder))
                created.existing.insert(arrival.fileId);
            // The server keeps it to the end of that day; the app deletes it after an hour or when the dialog closes.
            created.link = net::PhoneUploadShare::create(ocs, folder, QDateTime::currentDateTime().addSecs(3600));
            // Download hidden and a label (the create call ignores both on current servers).
            net::PhoneUploadShare::configure(ocs, created.link.id, label);
            if (created.link.permissions != net::PhoneUploadShare::createOnly) {
                // Never leave a wider link behind than asked for.
                net::PhoneUploadShare::remove(ocs, created.link.id);
                created.link = {};
                created.error = QCoreApplication::translate("PhoneUploadController",
                                                            "The server did not create an upload-only link.");
            }
        } catch (const net::NetworkError &error) {
            created.error = error.description();
        } catch (const std::exception &error) {
            created.error = QString::fromLocal8Bit(error.what());
        }
        return created;
    }).then(this, [this, generation, connection](Created created) {
        if (generation != m_generation) {
            // Stopped meanwhile: the link must not stay behind.
            if (!created.link.id.isEmpty())
                QThreadPool::globalInstance()->start(
                    [connection, id = created.link.id] { deleteShare(connection, id, 10'000); });
            return;
        }
        m_creating = false;
        if (!created.error.isEmpty() || created.link.id.isEmpty() || created.link.url.isEmpty()) {
            if (!created.link.id.isEmpty()) // half made (e.g. the label failed): not left behind
                QThreadPool::globalInstance()->start(
                    [connection, id = created.link.id] { deleteShare(connection, id, 10'000); });
            Q_EMIT failed(created.error);
            return;
        }
        m_shareId = created.link.id;
        m_token = created.link.token;
        m_url = created.link.url;
        m_folder = created.folder;
        m_known = created.existing;
        m_watching = true;
        Q_EMIT ready();
        m_poll.start();
        // After an hour the link goes, even when the dialog is still open.
        QTimer::singleShot(lifetimeMs, this, [this, generation] {
            if (generation == m_generation && hasLink()) {
                stop();
                Q_EMIT expired();
            }
        });
    });
}

void PhoneUploadService::watch(const QString &folder, const QSet<qint64> &known)
{
    ++m_generation;
    m_folder = folder;
    m_known = known;
    m_added.clear();
    m_watching = true;
}

void PhoneUploadService::stop()
{
    ++m_generation;
    m_poll.stop();
    m_creating = false;
    m_watching = false;
    if (!m_shareId.isEmpty() && m_session) {
        const auto connection = m_session->connection();
        const QString id = m_shareId;
        QThreadPool::globalInstance()->start([connection, id] { deleteShare(connection, id, 15'000); });
    }
    m_shareId.clear();
    m_url.clear();
    m_token.clear();
}

void PhoneUploadService::poll()
{
    if (!m_session || m_polling || !m_watching)
        return;
    m_polling = true;
    const auto connection = m_session->connection();
    const QString folder = m_folder;
    const QSet<qint64> known = m_known;
    auto properties = dav::prop::mediaIndex();
    if (m_session->features().has(ServerFeature::PlaceCountry))
        properties.append(dav::prop::metadataPlaceCountry);
    const auto generation = m_generation;
    QtConcurrent::run([connection, folder, known, properties]() -> Polled {
        Polled polled;
        try {
            const net::DavClient dav(connection);
            for (const auto &arrival : net::PhoneUploadShare::list(dav, folder)) {
                if (known.contains(arrival.fileId))
                    continue;
                polled.fresh.append(arrival.fileId);
                polled.paths.insert(arrival.fileId, arrival.path);
                polled.lastName = arrival.name;
            }
            if (!polled.fresh.isEmpty())
                polled.items = net::PhotosApi(connection).items(polled.fresh, properties);
        } catch (const net::NetworkError &error) {
            polled.error = error.description();
        } catch (const std::exception &error) {
            polled.error = QString::fromLocal8Bit(error.what());
        }
        return polled;
    }).then(this, [this, generation](Polled polled) {
        m_polling = false;
        if (generation != m_generation || !m_session)
            return;
        if (!polled.error.isEmpty()) {
            qCInfo(lcPhoneUpload) << "phone upload poll:" << polled.error;
            return;
        }
        if (polled.fresh.isEmpty())
            return;
        QList<qint64> indexed;
        if (!polled.items.empty()) {
            // Into the index right away, so the photos show before the next sync.
            try {
                m_session->store().upsert(polled.items);
            } catch (const store::SqlError &error) {
                // As a failed poll: these arrivals are looked at again in five seconds.
                qCInfo(lcPhoneUpload) << "phone upload poll:" << error.message();
                return;
            }
            for (const auto &item : polled.items)
                indexed.append(item.fileId);
        }
        for (const qint64 id : polled.fresh) {
            m_known.insert(id);
            m_added.insert(id);
        }
        if (!m_albumId.isEmpty()) {
            QVariantList list;
            for (const qint64 id : indexed)
                list.append(id);
            if (!list.isEmpty())
                m_session->addToAlbum(m_albumId, list);
            // Not in the index (the folder is not a timeline folder): by path, as uploads do.
            for (const qint64 id : polled.fresh) {
                if (indexed.contains(id))
                    continue;
                store::PendingOperation op;
                op.kind = store::PendingOperation::Kind::AlbumAdd;
                op.fileId = id;
                op.path = polled.paths.value(id);
                op.payload[u"albumId"_s] = m_albumId;
                op.payload[u"userPath"_s] = op.path;
                try {
                    store::OutboxQueue::enqueue(m_session->store(), op);
                } catch (const store::SqlError &error) {
                    qCWarning(lcPhoneUpload) << "could not add to the album:" << error.message();
                }
            }
            Q_EMIT m_session->outboxRunRequested();
        }
        Q_EMIT m_session->syncRequested(int(store::SyncEngine::Reconcile::IfDue));
        Q_EMIT arrived(int(m_added.size()), polled.lastName);
    });
}

} // namespace ncp::core
