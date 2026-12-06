// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderRuleModel.h"

#include "store/IndexQueries.h"
#include "store/OrganizeStore.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSettings>
#include <QSysInfo>
#include <QUuid>

Q_LOGGING_CATEGORY(lcFolderRules, "ncp.ui.folderrules")

using namespace Qt::StringLiterals;
using ncp::domain::FolderRule;

namespace ncp::ui {

namespace {

double nowSeconds()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

QString summaryOf(const FolderRule &rule)
{
    return core::FolderRuleRunner::summaryOf(rule);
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
    if (m_runner) {
        disconnect(m_runner, nullptr, this, nullptr);
        if (m_runner->running()) {
            // A run of the account left behind finishes (its actions are sent, the lease is given back).
            QPointer<core::Session> previous = m_session;
            connect(m_runner, &core::FolderRuleRunner::finished, m_runner,
                    [previous, runner = m_runner.data()](int count) {
                        if (previous && count > 0)
                            Q_EMIT previous->outboxRunRequested();
                        runner->deleteLater();
                    });
        } else {
            delete m_runner;
        }
        m_runner = nullptr;
    }
    if (m_running) {
        m_running = false;
        Q_EMIT runningChanged();
    }
    m_session = session;
    if (m_session) {
        m_runner = new core::FolderRuleRunner(m_session->store(), m_session->connection(), m_session);
        connect(m_runner, &core::FolderRuleRunner::finished, this, &FolderRuleModel::onFinished);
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
        folders = store::IndexQueries::knownFolders(m_session->store().db(), limit);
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
    if (!m_session || !m_runner || m_running || m_session->signedOut())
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
    m_forced = forced;
    m_runner->run(holderId(), QSysInfo::machineHostName());
}

void FolderRuleModel::onFinished(int count, const QString &error)
{
    m_running = false;
    Q_EMIT runningChanged();
    if (m_session && count > 0)
        Q_EMIT m_session->outboxRunRequested();
    reload();
    if (!error.isEmpty())
        Q_EMIT message(error);
    else if (count > 0 || m_forced)
        Q_EMIT message(tr("Folder rules acted on %n item(s).", nullptr, count));
}

} // namespace ncp::ui
