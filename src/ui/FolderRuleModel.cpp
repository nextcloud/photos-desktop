// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderRuleModel.h"

#include "net/Client.h"
#include "store/OrganizeStore.h"
#include "store/Outbox.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSettings>
#include <QSysInfo>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcFolderRules, "ncp.ui.folderrules")

using namespace Qt::StringLiterals;
using ncp::domain::FolderRule;

namespace ncp::ui {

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

/// Takes the lease; returns its ETag (to release it), nothing when another device holds it (`heldBy`).
std::optional<QString> acquireLease(const net::DavClient &dav, const QString &holder, const QString &device, QString *heldBy)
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

void releaseLease(const net::DavClient &dav, const QString &etag)
{
    try {
        dav.remove(dav.connection().filesUrl(domain::FolderRuleLease::path), etag);
    } catch (const net::NetworkError &error) {
        // It expires by itself.
        qCInfo(lcFolderRules) << "lease not released:" << error.description();
    }
}

QString summaryOf(const FolderRule &rule)
{
    if (rule.action == FolderRule::Action::AddToAlbum)
        return QCoreApplication::translate("FolderRuleModel", "New in %1 → album “%2”").arg(rule.folder, rule.album);
    return QCoreApplication::translate("FolderRuleModel", "New in %1 → %2").arg(rule.folder, rule.folder + u'/' + rule.pattern);
}

struct RunResult
{
    int count = 0;
    QString error;
};

RunResult runRules(const QString &databasePath, const net::ServerConnection &connection, const QString &holder, const QString &device)
{
    RunResult result;
    store::AccountStore store(databasePath);
    auto &db = store.db();
    QList<FolderRule> rules;
    QStringList folders;
    for (const auto &rule : store::Organize::folderRules(db)) {
        if (rule.isRunnable()) {
            rules.append(rule);
            folders.append(rule.folder);
        }
    }
    if (rules.isEmpty())
        return result;
    const auto steps = domain::FolderRulePlanner::plan(rules, store::Organize::folderRulePhotos(db, folders), store::Organize::handledFiles(db),
                                                       store::Organize::albumMembers(db));
    if (steps.isEmpty())
        return result;
    const net::DavClient dav(connection);
    QString heldBy;
    std::optional<QString> lease;
    try {
        lease = acquireLease(dav, holder, device, &heldBy);
    } catch (const net::NetworkError &error) {
        result.error = error.description();
        store::Organize::addLog(db, {0, {}, {}, nowSeconds(), 0, device, result.error});
        return result;
    }
    if (!lease) {
        result.error = QCoreApplication::translate("FolderRuleModel", "Not run: %1 is running the rules.").arg(heldBy);
        store::Organize::addLog(db, {0, {}, {}, nowSeconds(), 0, device, result.error});
        return result;
    }
    QHash<FileId, QString> moved;
    QHash<QString, QString> albumIds; // lower-case title → id
    QHash<QString, QList<FileId>> handled;
    db.transaction([&] {
        for (const auto &step : steps) {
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
                    const auto existing = db.scalar(u"SELECT id FROM album WHERE kind = 'own' AND lower(title) = ?"_s, {key});
                    if (existing) {
                        albumIds.insert(key, existing->toString());
                    } else {
                        // Created when missing (the outbox sends it before the additions).
                        const QString name = QString(step.album).replace(u'/', u'-');
                        store::PendingOperation create;
                        create.kind = store::PendingOperation::Kind::AlbumCreate;
                        create.payload[u"name"_s] = name;
                        store::OutboxQueue::enqueue(store, create);
                        albumIds.insert(key, u"own:"_s + name);
                    }
                }
                op.kind = store::PendingOperation::Kind::AlbumAdd;
                op.payload[u"albumId"_s] = albumIds.value(key);
                op.payload[u"userPath"_s] = op.path;
            }
            store::OutboxQueue::enqueue(store, op);
            handled[step.ruleId].append(step.fileId);
        }
        const double now = nowSeconds();
        for (const auto &rule : rules) {
            const auto ids = handled.value(rule.id);
            if (ids.isEmpty())
                continue;
            store::Organize::markHandled(db, rule.id, ids);
            store::Organize::addLog(db, {0, rule.id, rule.name.isEmpty() ? summaryOf(rule) : rule.name, now, int(ids.size()), device, {}});
            result.count += int(ids.size());
        }
    });
    releaseLease(dav, *lease);
    return result;
}

} // namespace


FolderRuleModel::FolderRuleModel(QObject *parent)
    : QObject(parent)
{
}

void FolderRuleModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    m_session = session;
    if (m_session) {
        m_wasSyncing = m_session->syncing();
        // After each sync, at most every 2 minutes.
        connect(m_session, &core::Session::syncChanged, this, [this] {
            const bool syncing = m_session->syncing();
            if (m_wasSyncing && !syncing)
                run(false);
            m_wasSyncing = syncing;
        });
    }
    Q_EMIT sessionChanged();
    reload();
}

QString FolderRuleModel::holderId() const
{
    // A random id per installation and account (not a hardware id).
    if (!m_session)
        return {};
    QSettings settings;
    const QString key = u"organize/folderRuleHolder/"_s +
                        QString::fromLatin1(QCryptographicHash::hash(m_session->accountId().toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    QString id = settings.value(key).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue(key, id);
    }
    return id;
}

void FolderRuleModel::reload()
{
    m_rules.clear();
    m_log.clear();
    if (m_session) {
        try {
            auto &db = m_session->store().db();
            for (const auto &rule : store::Organize::folderRules(db)) {
                QVariantMap map = rule.toJson().toVariantMap();
                map.insert(u"summary"_s, summaryOf(rule));
                map.insert(u"runnable"_s, rule.isRunnable());
                m_rules.append(map);
            }
            for (const auto &entry : store::Organize::log(db, 50)) {
                m_log.append(QVariantMap{{u"ranAt"_s, entry.ranAt},
                                         {u"ruleName"_s, entry.ruleName},
                                         {u"count"_s, entry.count},
                                         {u"device"_s, entry.device},
                                         {u"error"_s, entry.error}});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcFolderRules) << error.message();
        }
    }
    Q_EMIT rulesChanged();
    Q_EMIT logChanged();
}

FolderRule FolderRuleModel::fromMap(const QVariantMap &map)
{
    auto rule = FolderRule::fromJson(QJsonObject::fromVariantMap(map));
    rule.folder = rule.folder.trimmed();
    if (!rule.folder.isEmpty() && !rule.folder.startsWith(u'/'))
        rule.folder.prepend(u'/');
    while (rule.folder.size() > 1 && rule.folder.endsWith(u'/'))
        rule.folder.chop(1);
    return rule;
}

QString FolderRuleModel::saveRule(const QVariantMap &map)
{
    if (!m_session)
        return {};
    auto rule = fromMap(map);
    if (rule.id.isEmpty()) {
        rule.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        rule.createdAt = nowSeconds();
    } else if (rule.createdAt <= 0) {
        rule.createdAt = nowSeconds();
    }
    try {
        store::Organize::saveFolderRule(m_session->store().db(), rule);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
        return {};
    }
    reload();
    return rule.id;
}

void FolderRuleModel::removeRule(const QString &id)
{
    if (!m_session)
        return;
    try {
        store::Organize::removeFolderRule(m_session->store().db(), id);
    } catch (const store::SqlError &error) {
        Q_EMIT message(error.message());
    }
    reload();
}

void FolderRuleModel::setEnabled(const QString &id, bool enabled)
{
    for (const auto &value : m_rules) {
        QVariantMap map = value.toMap();
        if (map.value(u"id"_s).toString() == id) {
            map.insert(u"enabled"_s, enabled);
            saveRule(map);
            return;
        }
    }
}

int FolderRuleModel::preview(const QVariantMap &map)
{
    if (!m_session)
        return 0;
    auto rule = fromMap(map);
    if (rule.id.isEmpty())
        rule.id = u"preview"_s;
    if (rule.createdAt <= 0)
        rule.createdAt = nowSeconds();
    rule.enabled = true;
    if (!rule.isRunnable())
        return 0;
    try {
        auto &db = m_session->store().db();
        return int(domain::FolderRulePlanner::plan({rule}, store::Organize::folderRulePhotos(db, {rule.folder}),
                                                   store::Organize::handledFiles(db), store::Organize::albumMembers(db), 1'000'000)
                       .size());
    } catch (const store::SqlError &error) {
        qCWarning(lcFolderRules) << error.message();
        return 0;
    }
}

QStringList FolderRuleModel::knownFolders(int limit)
{
    QStringList folders;
    if (!m_session)
        return folders;
    try {
        auto s = m_session->store().db().prepare(
            u"SELECT DISTINCT rtrim(path, replace(path, '/', '')) AS folder FROM media WHERE mountType = '' ORDER BY folder LIMIT ?"_s);
        s.bind(1, qint64(limit));
        while (s.step()) {
            QString folder = s.text(0);
            if (folder.size() > 1 && folder.endsWith(u'/'))
                folder.chop(1);
            folders.append(folder);
        }
    } catch (const store::SqlError &error) {
        qCWarning(lcFolderRules) << error.message();
    }
    return folders;
}

void FolderRuleModel::runNow()
{
    run(true);
}

void FolderRuleModel::run(bool forced)
{
    if (!m_session || m_running || m_session->signedOut())
        return;
    if (!forced && nowSeconds() - m_lastRun < domain::FolderRulePlanner::minimumInterval)
        return;
    reload(); // the rules may have been changed in Settings
    bool any = false;
    for (const auto &rule : m_rules)
        any = any || rule.toMap().value(u"runnable"_s).toBool();
    if (!any) {
        if (forced)
            Q_EMIT message(tr("No folder rule is switched on."));
        return;
    }
    m_lastRun = nowSeconds();
    m_running = true;
    Q_EMIT runningChanged();
    const QString path = m_session->databasePath();
    const auto connection = m_session->connection();
    const QString holder = holderId();
    const QString device = QSysInfo::machineHostName();
    QPointer<core::Session> session = m_session;
    QtConcurrent::run([path, connection, holder, device] {
        try {
            return runRules(path, connection, holder, device);
        } catch (const std::exception &error) {
            return RunResult{0, QString::fromLocal8Bit(error.what())};
        }
    }).then(this, [this, forced, session](const RunResult &result) {
        m_running = false;
        Q_EMIT runningChanged();
        if (session && result.count > 0)
            Q_EMIT session->outboxRunRequested();
        reload();
        if (!result.error.isEmpty())
            Q_EMIT message(result.error);
        else if (result.count > 0 || forced)
            Q_EMIT message(tr("Folder rules acted on %n item(s).", nullptr, result.count));
    });
}

} // namespace ncp::ui
