// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "InsightsService.h"

#include "net/InsightsApi.h"
#include "store/CullStore.h"
#include "store/Sqlite.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcInsights, "ncp.insights")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {
/// Between two requests (Apple §16.5.1), and after a failure.
constexpr int pause = 250;
constexpr int retryPause = 60'000;
/// The header's numbers refresh at most this often (seconds).
constexpr double progressEvery = 3;

double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

/// Reads one batch: returns how many were asked for (0: nothing left), or -1 after a failure.
int readBatch(const QString &path, const net::ServerConnection &connection, const QList<FileId> &only = {})
{
    store::AccountStore db(path);
    store::CullStore cull(db);
    QList<FileId> ids;
    QHash<FileId, QString> etags;
    if (only.isEmpty()) {
        for (const auto &p : cull.photosWithoutExif(net::InsightsApi::batchSize)) {
            ids.append(p.id);
            etags.insert(p.id, p.etag);
        }
    } else {
        for (const auto &item : db.items(only)) {
            ids.append(item.fileId);
            etags.insert(item.fileId, item.etag);
        }
    }
    if (ids.isEmpty())
        return 0;
    const auto tags = net::InsightsApi(connection).exif(ids);
    db.db().transaction([&] {
        for (const auto id : ids) {
            // A photo the server does not return gets an empty row (read again only after it changed).
            const auto found = tags.find(id);
            cull.saveExif(id, etags.value(id), found == tags.end() ? domain::ExifFacts() : domain::ExifFacts::parse(found->second));
        }
    });
    return int(ids.size());
}
} // namespace

InsightsService *InsightsService::of(Session *session)
{
    if (!session)
        return nullptr;
    if (auto *existing = session->findChild<InsightsService *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    return new InsightsService(session);
}

InsightsService::InsightsService(Session *session)
    : QObject(session)
    , m_session(session)
{
    qRegisterMetaType<domain::InsightsSummary>();
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &InsightsService::step);
    // New and changed photos are read once the sync brought them.
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_started && !m_reading && m_session && path == m_session->databasePath() && tables.contains(u"media"_s))
                    m_timer.start(5000);
            });
}

void InsightsService::start()
{
    m_started = true;
    if (!m_busy && !m_timer.isActive())
        m_timer.start(0);
}

void InsightsService::step()
{
    if (!m_session || m_busy)
        return;
    m_busy = true;
    const QString path = m_session->databasePath();
    const auto connection = m_session->connection();
    QtConcurrent::run([path, connection]() -> std::tuple<int, int, int> {
        int asked = 0;
        try {
            asked = readBatch(path, connection);
            if (asked == 0) {
                // All read: facts of photos that left the index go.
                store::AccountStore db(path);
                store::CullStore(db).pruneExif();
            }
        } catch (const net::NetworkError &error) {
            qCWarning(lcInsights) << "EXIF:" << error.description();
            asked = -1;
        } catch (const store::SqlError &error) {
            qCWarning(lcInsights) << error.message();
            asked = -1;
        }
        int read = 0, total = 0;
        try {
            store::AccountStore db(path, store::Database::Mode::ReadOnly);
            std::tie(read, total) = store::CullStore(db).exifProgress();
        } catch (const store::SqlError &) {
        }
        return {asked, read, total};
    }).then(this, [this](const std::tuple<int, int, int> &outcome) {
        m_busy = false;
        const auto [asked, read, total] = outcome;
        const bool reading = asked > 0;
        const bool changed = reading != m_reading || read == total || now() - m_lastProgress >= progressEvery;
        m_reading = reading;
        if (changed && (read != m_read || total != m_total || !reading)) {
            m_read = read;
            m_total = total;
            m_lastProgress = now();
            Q_EMIT progressChanged();
        }
        if (asked > 0)
            m_timer.start(pause);
        else if (asked < 0)
            m_timer.start(retryPause);
    });
}

void InsightsService::summarize()
{
    if (!m_session)
        return;
    const QString path = m_session->databasePath();
    QtConcurrent::run([path]() -> domain::InsightsSummary {
        try {
            store::AccountStore db(path, store::Database::Mode::ReadOnly);
            std::vector<domain::InsightsRow> rows;
            for (auto &row : store::CullStore(db).insightsRows())
                rows.push_back(std::move(row.second));
            return domain::PhotoInsights::summarize(rows);
        } catch (const store::SqlError &error) {
            qCWarning(lcInsights) << error.message();
            return {};
        }
    }).then(this, [this](const domain::InsightsSummary &summary) { Q_EMIT summaryReady(summary); });
}

void InsightsService::photos(const QString &filterText)
{
    if (!m_session)
        return;
    const auto filter = domain::InsightsFilter::fromString(filterText);
    if (!filter) {
        Q_EMIT photosReady(filterText, {});
        return;
    }
    const QString path = m_session->databasePath();
    const auto f = *filter;
    QtConcurrent::run([path, f]() -> QList<FileId> {
        QList<FileId> ids;
        try {
            store::AccountStore db(path, store::Database::Mode::ReadOnly);
            for (const auto &[id, row] : store::CullStore(db).insightsRows()) {
                if (f.matches(row.facts, row.mark))
                    ids.append(id);
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcInsights) << error.message();
        }
        return ids;
    }).then(this, [this, filterText](const QList<FileId> &ids) { Q_EMIT photosReady(filterText, ids); });
}

QString InsightsService::exposureLine(FileId fileId)
{
    if (!m_session || fileId == 0)
        return {};
    try {
        if (const auto facts = store::CullStore(m_session->store()).exif(fileId))
            return domain::PhotoInsights::exposureLine(*facts);
    } catch (const store::SqlError &error) {
        qCWarning(lcInsights) << error.message();
        return {};
    }
    // Read from the server for that photo (once per run).
    if (m_asked.contains(fileId))
        return {};
    m_asked.insert(fileId);
    const QString path = m_session->databasePath();
    const auto connection = m_session->connection();
    QtConcurrent::run([path, connection, fileId]() -> bool {
        try {
            return readBatch(path, connection, {fileId}) > 0;
        } catch (const net::NetworkError &error) {
            qCInfo(lcInsights) << "EXIF of" << fileId << error.description();
        } catch (const store::SqlError &error) {
            qCWarning(lcInsights) << error.message();
        }
        return false;
    }).then(this, [this, fileId](bool ok) {
        if (ok)
            Q_EMIT factsChanged(fileId);
    });
    return {};
}

} // namespace ncp::core
