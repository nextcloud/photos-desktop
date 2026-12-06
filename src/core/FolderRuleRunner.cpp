// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderRuleRunner.h"

#include "store/IndexQueries.h"
#include "store/OrganizeStore.h"
#include "store/Outbox.h"
#include "store/Readers.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLoggingCategory>
#include <QPointer>
#include <QtConcurrent/QtConcurrentRun>
#include <QThreadPool>

Q_LOGGING_CATEGORY(lcFolderRuleRunner, "ncp.core.folderrules")

using namespace Qt::StringLiterals;
using ncp::domain::FolderRule;

namespace ncp::core {

namespace {

double nowSeconds()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

QString etagOf(const net::Response &response)
{
    QString etag = QString::fromUtf8(response.header("oc-etag"));
    if (etag.isEmpty())
        etag = QString::fromUtf8(response.header("etag"));
    etag.remove(u"W/"_s);
    etag.remove(u'"');
    return etag.trimmed();
}

} // namespace

std::optional<QString> FolderRuleRunner::acquireLease(const net::DavClient &dav, const QString &holder,
                                                      const QString &device, QString *heldBy)
{
    const QUrl url = dav.connection().filesUrl(domain::FolderRuleLease::path);
    net::Request get;
    get.method = "GET";
    get.url = url;
    const auto current = dav.send(get);
    QString expected;
    if (current.status == 200) {
        if (!domain::FolderRuleLease::canAcquire(current.data, holder, nowSeconds(), heldBy))
            return std::nullopt;
        expected = etagOf(current);
    } else if (current.status != 404) {
        net::HttpClient::throwIfError(current);
    }
    auto put = [&] {
        net::Request request;
        request.method = "PUT";
        request.url = url;
        request.headers = dav.connection().standardHeaders();
        request.header("Content-Type", "application/json");
        if (expected.isEmpty())
            request.header("If-None-Match", "*");
        else
            request.header("If-Match", '"' + expected.toUtf8() + '"');
        request.body = domain::FolderRuleLease::make(holder, device, nowSeconds());
        return dav.send(request);
    };
    auto response = put();
    if (response.status == 404 || response.status == 409) {
        // The folder is missing.
        dav.mkcolRecursive(domain::FolderRuleLease::path.section(u'/', 0, -2));
        response = put();
    }
    if (response.status == 412) {
        // Another device was faster.
        if (heldBy)
            *heldBy = QCoreApplication::translate("FolderRuleModel", "another device");
        return std::nullopt;
    }
    net::HttpClient::throwIfError(response);
    return etagOf(response);
}

void FolderRuleRunner::releaseLease(const net::DavClient &dav, const QString &etag)
{
    try {
        dav.remove(dav.connection().filesUrl(domain::FolderRuleLease::path), etag);
    } catch (const net::NetworkError &error) {
        // It expires by itself.
        qCInfo(lcFolderRuleRunner) << "lease not released:" << error.description();
    }
}

QString FolderRuleRunner::summaryOf(const FolderRule &rule)
{
    if (rule.action == FolderRule::Action::AddToAlbum)
        return QCoreApplication::translate("FolderRuleModel", "New in %1 → album “%2”").arg(rule.folder, rule.album);
    return QCoreApplication::translate("FolderRuleModel", "New in %1 → %2")
        .arg(rule.folder, rule.folder + u'/' + rule.pattern);
}

FolderRuleRunner::FolderRuleRunner(store::AccountStore &writer, net::ServerConnection connection, QObject *parent)
    : QObject(parent), m_writer(writer), m_connection(std::move(connection))
{
}

FolderRuleRunner::Plan FolderRuleRunner::plan(store::Database &db)
{
    Plan result;
    QStringList folders;
    for (const auto &rule : store::Organize::folderRules(db)) {
        if (rule.isRunnable()) {
            result.rules.append(rule);
            folders.append(rule.folder);
        }
    }
    if (result.rules.isEmpty())
        return result;
    result.steps =
        domain::FolderRulePlanner::plan(result.rules, store::Organize::folderRulePhotos(db, folders),
                                        store::Organize::handledFiles(db), store::Organize::albumMembers(db));
    return result;
}

void FolderRuleRunner::logFailure(store::AccountStore &writer, const QString &device, const QString &error)
{
    store::Organize::addLog(writer.db(), {0, {}, {}, nowSeconds(), 0, device, error});
}

int FolderRuleRunner::apply(store::AccountStore &writer, const Plan &plan, const QString &device)
{
    int count = 0;
    auto &db = writer.db();
    QHash<FileId, QString> moved;
    QHash<QString, QString> albumIds; // lower-case title → id
    QHash<QString, QList<FileId>> handled;
    db.transaction([&] {
        for (const auto &step : plan.steps) {
            store::PendingOperation op;
            op.fileId = step.fileId;
            op.path = moved.value(step.fileId, step.path);
            op.etag = step.etag;
            if (!step.destination.isEmpty()) {
                op.kind = store::PendingOperation::Kind::Move;
                op.payload[u"destination"_s] = step.destination;
                moved.insert(step.fileId, step.destination);
            } else {
                const QString key = step.album.toLower();
                if (!albumIds.contains(key)) {
                    if (const auto existing = store::IndexQueries::ownAlbumId(db, key)) {
                        albumIds.insert(key, *existing);
                    } else {
                        // Created when missing (the outbox sends it before the additions).
                        const QString name = QString(step.album).replace(u'/', u'-');
                        store::PendingOperation create;
                        create.kind = store::PendingOperation::Kind::AlbumCreate;
                        create.payload[u"name"_s] = name;
                        store::OutboxQueue::enqueue(writer, create);
                        albumIds.insert(key, u"own:"_s + name);
                    }
                }
                op.kind = store::PendingOperation::Kind::AlbumAdd;
                op.payload[u"albumId"_s] = albumIds.value(key);
                op.payload[u"userPath"_s] = op.path;
            }
            store::OutboxQueue::enqueue(writer, op);
            handled[step.ruleId].append(step.fileId);
        }
        const double now = nowSeconds();
        for (const auto &rule : plan.rules) {
            const auto ids = handled.value(rule.id);
            if (ids.isEmpty())
                continue;
            store::Organize::markHandled(db, rule.id, ids);
            store::Organize::addLog(
                db, {0, rule.id, rule.name.isEmpty() ? summaryOf(rule) : rule.name, now, int(ids.size()), device, {}});
            count += int(ids.size());
        }
    });
    return count;
}

void FolderRuleRunner::run(const QString &holder, const QString &device)
{
    if (m_running)
        return;
    m_running = true;
    struct Prepared
    {
        Plan plan;
        std::optional<QString> lease;
        /// Why the run does not act (the lease is held, the network failed); logged.
        QString refused;
        /// A failure before anything was decided (not logged).
        QString error;
    };
    const QString path = m_writer.path();
    const auto connection = m_connection;
    QtConcurrent::run([path, connection, holder, device] {
        Prepared prepared;
        try {
            prepared.plan = plan(store::threadReader(path).db());
            if (prepared.plan.steps.isEmpty())
                return prepared;
            const net::DavClient dav(connection);
            QString heldBy;
            try {
                prepared.lease = acquireLease(dav, holder, device, &heldBy);
            } catch (const net::NetworkError &error) {
                prepared.refused = error.description();
                return prepared;
            }
            if (!prepared.lease)
                prepared.refused =
                    QCoreApplication::translate("FolderRuleModel", "Not run: %1 is running the rules.").arg(heldBy);
        } catch (const std::exception &error) {
            prepared.error = QString::fromLocal8Bit(error.what());
        }
        return prepared;
    }).then(this, [this, connection, device](const Prepared &prepared) {
        Result result;
        result.error = prepared.error.isEmpty() ? prepared.refused : prepared.error;
        try {
            if (!prepared.refused.isEmpty())
                logFailure(m_writer, device, prepared.refused);
            else if (prepared.lease)
                result.count = apply(m_writer, prepared.plan, device);
        } catch (const std::exception &error) {
            result.count = 0;
            result.error = QString::fromLocal8Bit(error.what());
        }
        if (prepared.lease) {
            QThreadPool::globalInstance()->start(
                [connection, lease = *prepared.lease] { releaseLease(net::DavClient(connection), lease); });
        }
        m_running = false;
        Q_EMIT finished(result.count, result.error);
    });
}

} // namespace ncp::core
