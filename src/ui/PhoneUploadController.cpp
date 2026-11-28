// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhoneUploadController.h"

#include "domain/PhoneUploadQr.h"
#include "net/PhoneUploadShare.h"
#include "net/PhotosApi.h"
#include "store/Outbox.h"
#include "store/SyncEngine.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QThreadPool>
#include <QDateTime>
#include <QImage>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcPhoneUpload, "ncp.phoneupload")

namespace ncp::ui {

namespace {

/// The link stays usable this long; the dialog deletes it earlier when it closes.
constexpr int lifetimeMs = 60 * 60 * 1000;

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
    QList<qint64> indexed;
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

PhoneUploadController::PhoneUploadController(QObject *parent)
    : QObject(parent)
{
    m_poll.setInterval(5000);
    connect(&m_poll, &QTimer::timeout, this, &PhoneUploadController::poll);
}

PhoneUploadController::~PhoneUploadController()
{
    if (!m_shareId.isEmpty() && m_session)
        deleteShare(m_session->connection(), m_shareId, 3000);
}

void PhoneUploadController::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_state != u"idle")
        stop();
    m_session = session;
    Q_EMIT sessionChanged();
}

void PhoneUploadController::setAlbumId(const QString &albumId)
{
    if (m_albumId == albumId)
        return;
    m_albumId = albumId;
    Q_EMIT albumIdChanged();
}

bool PhoneUploadController::available() const
{
    return m_session && m_session->features().has(ServerFeature::PublicLinks) && !m_session->signedOut();
}

void PhoneUploadController::setState(const QString &state, const QString &error)
{
    m_state = state;
    m_error = error;
    Q_EMIT stateChanged();
}

QString PhoneUploadController::qrDataUrl(const QString &text, int scale)
{
    const auto code = domain::PhoneUploadQr::encodeText(text);
    if (code.isNull())
        return {};
    constexpr int border = 4;
    const int side = (code.size() + 2 * border) * scale;
    QImage image(side, side, QImage::Format_Grayscale8);
    image.fill(255);
    for (int y = 0; y < code.size(); ++y) {
        for (int x = 0; x < code.size(); ++x) {
            if (!code.module(x, y))
                continue;
            for (int dy = 0; dy < scale; ++dy) {
                uchar *line = image.scanLine((y + border) * scale + dy);
                std::fill(line + (x + border) * scale, line + (x + border + 1) * scale, uchar(0));
            }
        }
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return u"data:image/png;base64,"_s + QString::fromLatin1(png.toBase64());
}

void PhoneUploadController::start()
{
    if (!m_session || m_state == u"creating" || m_state == u"ready")
        return;
    setState(u"creating"_s);
    m_known.clear();
    m_added.clear();
    m_lastArrival.clear();
    Q_EMIT arrivalsChanged();
    const auto connection = m_session->connection();
    QString base = m_session->features().userConfig.photosLocation;
    const QString folder = net::PhoneUploadShare::folderFor(base, QDate::currentDate());
    const QString label = tr("Add from Phone");
    const auto generation = ++m_generation;
    QtConcurrent::run([connection, folder, label]() -> Created {
        Created created;
        created.folder = folder;
        try {
            const net::OcsClient ocs(connection);
            if (!publicUploadAllowed(ocs)) {
                created.error = QCoreApplication::translate("PhoneUploadController",
                                                            "Your Nextcloud does not allow uploads through public links.");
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
                created.error = QCoreApplication::translate("PhoneUploadController", "The server did not create an upload-only link.");
            }
        } catch (const net::NetworkError &error) {
            created.error = error.description();
        } catch (const std::exception &error) {
            created.error = QString::fromLocal8Bit(error.what());
        }
        return created;
    }).then(this, [this, generation, connection](Created created) {
        if (generation != m_generation) {
            // Closed meanwhile: the link must not stay behind.
            if (!created.link.id.isEmpty())
                QThreadPool::globalInstance()->start([connection, id = created.link.id] { deleteShare(connection, id, 10'000); });
            return;
        }
        if (!created.error.isEmpty() || created.link.id.isEmpty() || created.link.url.isEmpty()) {
            if (!created.link.id.isEmpty()) // half made (e.g. the label failed): not left behind
                QThreadPool::globalInstance()->start([connection, id = created.link.id] { deleteShare(connection, id, 10'000); });
            setState(u"failed"_s, created.error.isEmpty() ? tr("The link could not be created.") : created.error);
            return;
        }
        m_shareId = created.link.id;
        m_token = created.link.token;
        m_url = created.link.url;
        m_folder = created.folder;
        m_known = created.existing;
        m_qrSource = qrDataUrl(m_url);
        m_expiresText = tr("The link works until %1.").arg(QLocale().toString(QTime::currentTime().addMSecs(lifetimeMs), QLocale::ShortFormat));
        setState(u"ready"_s);
        m_poll.start();
        // After an hour the link goes, even when the dialog is still open.
        QTimer::singleShot(lifetimeMs, this, [this, generation] {
            if (generation == m_generation && m_state == u"ready") {
                stop();
                setState(u"failed"_s, tr("The link has expired. Start again to get a new one."));
            }
        });
    });
}

void PhoneUploadController::stop()
{
    ++m_generation;
    m_poll.stop();
    if (!m_shareId.isEmpty() && m_session) {
        const auto connection = m_session->connection();
        const QString id = m_shareId;
        QThreadPool::globalInstance()->start([connection, id] { deleteShare(connection, id, 15'000); });
    }
    m_shareId.clear();
    m_url.clear();
    m_token.clear();
    m_qrSource.clear();
    setState(u"idle"_s);
}

void PhoneUploadController::poll()
{
    if (!m_session || m_polling || m_state != u"ready")
        return;
    m_polling = true;
    const auto connection = m_session->connection();
    const QString folder = m_folder;
    const QSet<qint64> known = m_known;
    const QString databasePath = m_session->databasePath();
    auto properties = dav::prop::mediaIndex();
    if (m_session->features().has(ServerFeature::PlaceCountry))
        properties.append(dav::prop::metadataPlaceCountry);
    const auto generation = m_generation;
    QtConcurrent::run([connection, folder, known, databasePath, properties]() -> Polled {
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
            if (!polled.fresh.isEmpty()) {
                // Into the index right away, so the photos show before the next sync.
                const net::PhotosApi api(connection);
                const auto items = api.items(polled.fresh, properties);
                if (!items.empty()) {
                    store::AccountStore writer(databasePath);
                    writer.upsert(items);
                    for (const auto &item : items)
                        polled.indexed.append(item.fileId);
                }
            }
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
        for (const qint64 id : polled.fresh) {
            m_known.insert(id);
            m_added.insert(id);
        }
        m_lastArrival = polled.lastName;
        if (!m_albumId.isEmpty()) {
            QVariantList indexed;
            for (const qint64 id : polled.indexed)
                indexed.append(id);
            if (!indexed.isEmpty())
                m_session->addToAlbum(m_albumId, indexed);
            // Not in the index (the folder is not a timeline folder): by path, as uploads do.
            for (const qint64 id : polled.fresh) {
                if (polled.indexed.contains(id))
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
            QMetaObject::invokeMethod(m_session, "outboxRunRequested");
        }
        QMetaObject::invokeMethod(m_session, "syncRequested", Q_ARG(int, int(store::SyncEngine::Reconcile::IfDue)));
        Q_EMIT arrivalsChanged();
    });
}

} // namespace ncp::ui
