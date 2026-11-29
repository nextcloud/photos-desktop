// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SmartOfflineModel.h"

#include "core/SmartOfflineManager.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace SO = domain::SmartOffline;
using core::SmartOfflineManager;

SmartOfflineModel::SmartOfflineModel(QObject *parent)
    : QObject(parent)
{
}

void SmartOfflineModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    disconnect(m_connection);
    m_session = session;
    if (auto *manager = SmartOfflineManager::of(session))
        m_connection = connect(manager, &SmartOfflineManager::changed, this, &SmartOfflineModel::changed);
    Q_EMIT changed();
}

QString SmartOfflineModel::budget() const
{
    return SO::toString(SmartOfflineManager::budget());
}

void SmartOfflineModel::setBudget(const QString &budget)
{
    const auto value = SO::budgetFromString(budget);
    if (value == SmartOfflineManager::budget())
        return;
    SmartOfflineManager::setBudget(value);
    // Off removes everything; a smaller budget removes what no longer fits; a larger one downloads more.
    if (auto *manager = SmartOfflineManager::of(m_session))
        manager->requestPass(true);
    Q_EMIT changed();
}

bool SmartOfflineModel::keepOriginals() const
{
    return SmartOfflineManager::quality() == SO::Quality::Original;
}

void SmartOfflineModel::setKeepOriginals(bool keep)
{
    if (keep == keepOriginals())
        return;
    SmartOfflineManager::setQuality(keep ? SO::Quality::Original : SO::Quality::Screen);
    if (auto *manager = SmartOfflineManager::of(m_session))
        manager->requestPass(true);
    Q_EMIT changed();
}

QVariantMap SmartOfflineModel::state() const
{
    const auto *manager = m_session ? SmartOfflineManager::of(m_session) : nullptr;
    return manager ? manager->state() : QVariantMap();
}

QString SmartOfflineModel::usageText() const
{
    const auto s = state();
    const int count = s.value(u"count"_s).toInt();
    if (count == 0)
        return tr("Nothing kept yet.");
    // "1.2 GB · 1,840 photos"
    return QLocale().formattedDataSize(qint64(s.value(u"bytes"_s).toDouble()), 1, QLocale::DataSizeTraditionalFormat) + u" · "_s +
           tr("%n photo(s)", "", count);
}

QString SmartOfflineModel::coverageText() const
{
    const auto s = state();
    QStringList parts;
    if (s.value(u"recentSince"_s).isValid()) {
        const QDate since = QDateTime::fromSecsSinceEpoch(qint64(s.value(u"recentSince"_s).toDouble())).date();
        parts << tr("your photos since %1").arg(QLocale().toString(since, u"MMMM yyyy"_s));
    }
    if (const int n = s.value(u"favorites"_s).toInt(); n > 0)
        parts << tr("%n favorite(s)", "", n);
    if (const int n = s.value(u"onThisDay"_s).toInt(); n > 0)
        parts << tr("%n photo(s) of the coming days' memories", "", n);
    if (const int n = s.value(u"albums"_s).toInt(); n > 0)
        parts << tr("photos of %n album(s) you opened recently", "", n);
    if (parts.isEmpty())
        return {};
    QString text = QLocale().createSeparatedList(parts);
    text[0] = text[0].toUpper();
    return text + u'.';
}

QString SmartOfflineModel::statusText() const
{
    const auto s = state();
    if (SmartOfflineManager::budget() == SO::Budget::Off)
        return {};
    if (s.value(u"running"_s).toBool())
        return tr("Updating…");
    const QString why = s.value(u"why"_s).toString();
    const int remaining = s.value(u"remaining"_s).toInt();
    if (why == u"metered")
        return tr("Waiting for a connection that is not metered to download.");
    if (why == u"powerSaving")
        return tr("Waiting until power saving is off to download.");
    if (why == u"offline")
        return tr("Waiting for a connection to download.");
    if (remaining > 0)
        return tr("%n more photo(s) to download.", "", remaining);
    return {};
}

void SmartOfflineModel::updateNow()
{
    if (auto *manager = SmartOfflineManager::of(m_session))
        manager->requestPass(true);
}

void SmartOfflineModel::removeAll()
{
    if (auto *manager = SmartOfflineManager::of(m_session))
        manager->removeAll();
}

QString SmartOfflineModel::stateJson() const
{
    return QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(state())).toJson(QJsonDocument::Compact));
}

} // namespace ncp::ui
