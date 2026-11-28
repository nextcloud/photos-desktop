// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SmartAlbumSync.h"

#include "InsightsService.h"
#include "net/Client.h"
#include "store/Sqlite.h"
#include "store/SmartAlbumStore.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcSmartAlbumSync, "ncp.smartalbums.sync")

using namespace Qt::StringLiterals;
using ncp::domain::SmartAlbumList;
using ncp::domain::SmartAlbumRow;

namespace ncp::core {

namespace {
/// At most this often after syncs (Apple: 2 minutes).
constexpr int minimumInterval = 120;
/// Tries when another device writes in between.
constexpr int attempts = 4;

double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

QString etagOf(const net::Response &response)
{
    QString etag = QString::fromUtf8(response.header("oc-etag"));
    if (etag.isEmpty())
        etag = QString::fromUtf8(response.header("etag"));
    return etag.remove(u"W/"_s).remove(u'"').trimmed();
}

QString folderOf(const QString &path)
{
    return path.left(path.lastIndexOf(u'/'));
}
} // namespace

SmartAlbumSync *SmartAlbumSync::of(Session *session)
{
    if (!session)
        return nullptr;
    if (auto *existing = session->findChild<SmartAlbumSync *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    return new SmartAlbumSync(session);
}

SmartAlbumSync::SmartAlbumSync(Session *session)
    : QObject(session)
    , m_session(session)
{
    load();
    // After every sync of the library (throttled), and soon after a smart album changed here.
    connect(session, &Session::syncChanged, this, [this] {
        if (m_session && !m_session->syncing())
            sync(false);
    });
    m_changeTimer.setSingleShot(true);
    m_changeTimer.setInterval(1500);
    connect(&m_changeTimer, &QTimer::timeout, this, [this] { sync(true); });
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && tables.contains(u"smartAlbum"_s))
                    m_changeTimer.start();
            });
    QTimer::singleShot(3000, this, [this] { sync(true); });
}

QString SmartAlbumSync::stateFile() const
{
    return m_session ? m_session->databasePath() + u".smart-albums.json"_s : QString();
}

void SmartAlbumSync::load()
{
    QFile file(stateFile());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject state = QJsonDocument::fromJson(file.readAll()).object();
    m_etag = state.value(u"etag").toString();
    const QByteArray list = QJsonDocument(state.value(u"list").toObject()).toJson(QJsonDocument::Compact);
    m_known = SmartAlbumList::decode(list).value_or(SmartAlbumList());
}

void SmartAlbumSync::persist() const
{
    QSaveFile file(stateFile());
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject{{u"etag"_s, m_etag}, {u"list"_s, m_known.toJson()}}).toJson(QJsonDocument::Compact));
    file.commit();
}

void SmartAlbumSync::sync(bool force)
{
    if (!m_session || m_session->signedOut() || !m_session->connection().serverUrl.isValid())
        return;
    if (m_syncing) {
        m_again = true;
        return;
    }
    if (!force && m_lastSync.isValid() && m_lastSync.secsTo(QDateTime::currentDateTimeUtc()) < minimumInterval)
        return;
    m_lastSync = QDateTime::currentDateTimeUtc();
    std::vector<SmartAlbumRow> rows;
    try {
        rows = store::SmartAlbums::rows(m_session->store().db());
    } catch (const store::SqlError &error) {
        qCWarning(lcSmartAlbumSync) << error.message();
        return;
    }
    const double stamp = now();
    const SmartAlbumList local = domain::SmartAlbumSyncing::reconcile(m_known, rows, stamp);
    m_syncing = true;
    const auto connection = m_session->connection();
    QtConcurrent::run([connection, local, stamp] { return exchange(connection, local, stamp); })
        .then(this, [this, local, rows](const FileResult &result) { finished(result, local, rows); });
}

void SmartAlbumSync::finished(const FileResult &result, const SmartAlbumList &sent, const std::vector<SmartAlbumRow> &snapshot)
{
    m_syncing = false;
    if (!result.ok) {
        // Offline or refused: what changed here is kept (stamped) and sent next time.
        m_known = sent;
        m_error = result.error;
        persist();
        qCInfo(lcSmartAlbumSync) << "not synced:" << result.error;
        // A busy or unreachable server: once more a minute later (then with the next library sync).
        if (!m_retryPending) {
            m_retryPending = true;
            QTimer::singleShot(60'000, this, [this] {
                m_retryPending = false;
                sync(true);
            });
        }
    } else {
        m_known = result.list;
        m_etag = result.etag;
        m_error.clear();
        if (m_session) {
            try {
                auto &db = m_session->store().db();
                const auto rows = store::SmartAlbums::rows(db);
                // Albums changed here while the sync ran keep their change; the next sync sends it.
                QHash<QString, QString> before;
                for (const auto &row : snapshot)
                    before.insert(row.id, row.name + u'\n' + row.rule);
                QSet<QString> touched;
                for (const auto &row : rows) {
                    if (before.value(row.id) != row.name + u'\n' + row.rule)
                        touched.insert(row.id);
                    before.remove(row.id);
                }
                for (auto it = before.cbegin(); it != before.cend(); ++it)
                    touched.insert(it.key());
                auto changes = domain::SmartAlbumSyncing::changes(m_known, rows);
                std::erase_if(changes.upserts, [&](const domain::SmartAlbumRecord &record) { return touched.contains(record.id); });
                changes.removals.removeIf([&](const QString &id) { return touched.contains(id); });
                if (!touched.isEmpty())
                    m_again = true;
                if (!changes.isEmpty())
                    qCInfo(lcSmartAlbumSync) << "from the server:" << changes.upserts.size() << "new or changed," << changes.removals.size() << "deleted";
                store::SmartAlbums::apply(db, changes);
            } catch (const store::SqlError &error) {
                qCWarning(lcSmartAlbumSync) << error.message();
            }
        }
        persist();
        if (result.wrote)
            qCInfo(lcSmartAlbumSync) << "wrote" << result.list.live().size() << "smart albums";
    }
    // Camera and lens conditions match the EXIF Insights reads: keep it reading while such an album exists.
    if (m_session) {
        for (const auto &record : m_known.live()) {
            if (record.smartRule().needsCamera()) {
                if (auto *insights = InsightsService::of(m_session))
                    insights->start();
                break;
            }
        }
    }
    Q_EMIT synced();
    if (std::exchange(m_again, false))
        QTimer::singleShot(0, this, [this] { sync(true); });
}

SmartAlbumSync::FileResult SmartAlbumSync::exchange(const net::ServerConnection &connection, const SmartAlbumList &local, double stamp)
{
    FileResult result;
    try {
        net::DavClient dav(connection);
        const QUrl url = connection.filesUrl(SmartAlbumList::path);
        for (int attempt = 0; attempt < attempts; ++attempt) {
            const auto current = dav.get(url, {{"Accept", "application/json"}});
            std::optional<SmartAlbumList> remote;
            QString etag;
            if (current.status != 404) {
                net::HttpClient::throwIfError(current);
                remote = SmartAlbumList::decode(current.data);
                if (!remote) {
                    // Not a list this version reads: never overwritten.
                    result.error = u"The shared smart album file cannot be read."_s;
                    return result;
                }
                etag = etagOf(current);
            }
            const SmartAlbumList merged = remote.value_or(SmartAlbumList()).merged(local, stamp);
            // Nothing new here: no write (and an empty list is not written at all).
            if (remote && merged == *remote) {
                result = {true, *remote, etag, {}, false};
                return result;
            }
            if (!remote && merged.records.empty()) {
                result = {true, local, {}, {}, false};
                return result;
            }
            net::Request request;
            request.method = "PUT";
            request.url = url;
            request.headers = connection.standardHeaders();
            request.header("Content-Type", "application/json; charset=utf-8");
            if (remote)
                request.header("If-Match", '"' + etag.toUtf8() + '"');
            else
                request.header("If-None-Match", "*");
            request.body = merged.encode();
            auto written = dav.send(request);
            if (written.status == 404 || written.status == 409) {
                // The folder is missing.
                dav.mkcolRecursive(folderOf(SmartAlbumList::path));
                written = dav.send(request);
            }
            if (written.status == 412)
                continue; // Another device wrote in between: read, merge and try again.
            net::HttpClient::throwIfError(written);
            result = {true, merged, etagOf(written), {}, true};
            return result;
        }
        result.error = u"Another device kept changing the smart albums."_s;
    } catch (const net::NetworkError &error) {
        result.error = error.description();
    }
    return result;
}

} // namespace ncp::core
