// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DesktopSearch.h"

#include <QDBusConnection>
#include <QDBusMetaType>

using namespace Qt::StringLiterals;

namespace ncp::platform {

namespace {
const QString busName = u"com.nextcloud.photos.SearchProvider"_s;
const QString runnerPath = u"/runner"_s;
const QString gnomePath = u"/com/nextcloud/photos/SearchProvider"_s;
} // namespace

QDBusArgument &operator<<(QDBusArgument &argument, const KRunnerMatch &match)
{
    argument.beginStructure();
    argument << match.id << match.text << match.iconName << match.type << match.relevance << match.properties;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, KRunnerMatch &match)
{
    argument.beginStructure();
    argument >> match.id >> match.text >> match.iconName >> match.type >> match.relevance >> match.properties;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const KRunnerAction &action)
{
    argument.beginStructure();
    argument << action.id << action.text << action.iconName;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, KRunnerAction &action)
{
    argument.beginStructure();
    argument >> action.id >> action.text >> action.iconName;
    argument.endStructure();
    return argument;
}

DesktopSearch::DesktopSearch(Provider provider, QObject *parent)
    : QObject(parent)
    , m_provider(std::move(provider))
{
    qDBusRegisterMetaType<KRunnerMatch>();
    qDBusRegisterMetaType<KRunnerMatches>();
    qDBusRegisterMetaType<KRunnerAction>();
    qDBusRegisterMetaType<KRunnerActions>();
    qDBusRegisterMetaType<QList<QVariantMap>>();
}

bool DesktopSearch::registerOnBus()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    auto *runner = new QObject(this);
    new KRunnerAdaptor(runner, this);
    auto *gnome = new QObject(this);
    new GnomeSearchAdaptor(gnome, this);
    const bool objects = bus.registerObject(runnerPath, runner, QDBusConnection::ExportAdaptors) &&
                         bus.registerObject(gnomePath, gnome, QDBusConnection::ExportAdaptors);
    return objects && bus.registerService(busName);
}

QList<DesktopSearchEntry> DesktopSearch::search(const QString &query)
{
    const auto entries = m_provider ? m_provider(query) : QList<DesktopSearchEntry>();
    for (const auto &entry : entries)
        m_last.insert(entry.id, entry);
    return entries;
}

std::optional<DesktopSearchEntry> DesktopSearch::entry(const QString &id) const
{
    const auto it = m_last.constFind(id);
    if (it == m_last.constEnd())
        return std::nullopt;
    return *it;
}

// MARK: - KRunner

KRunnerAdaptor::KRunnerAdaptor(QObject *object, DesktopSearch *search)
    : QDBusAbstractAdaptor(object)
    , m_search(search)
{
}

KRunnerActions KRunnerAdaptor::Actions()
{
    return {};
}

KRunnerMatches KRunnerAdaptor::Match(const QString &query)
{
    m_query = query;
    KRunnerMatches matches;
    for (const auto &entry : m_search->search(query)) {
        KRunnerMatch match;
        match.id = entry.id;
        match.text = entry.title;
        match.iconName = entry.icon;
        match.type = entry.relevance >= 0.99 ? 100 : 30; // ExactMatch, PossibleMatch
        match.relevance = entry.relevance;
        if (!entry.subtitle.isEmpty())
            match.properties.insert(u"subtext"_s, entry.subtitle);
        matches.append(match);
    }
    return matches;
}

void KRunnerAdaptor::Run(const QString &matchId, const QString &actionId)
{
    Q_UNUSED(actionId)
    Q_EMIT m_search->activated(matchId, m_query);
}

void KRunnerAdaptor::Teardown()
{
    m_query.clear();
}

// MARK: - GNOME Shell

GnomeSearchAdaptor::GnomeSearchAdaptor(QObject *object, DesktopSearch *search)
    : QDBusAbstractAdaptor(object)
    , m_search(search)
{
}

QStringList GnomeSearchAdaptor::GetInitialResultSet(const QStringList &terms)
{
    QStringList ids;
    for (const auto &entry : m_search->search(terms.join(u' ')))
        ids.append(entry.id);
    return ids;
}

QStringList GnomeSearchAdaptor::GetSubsearchResultSet(const QStringList &previousResults, const QStringList &terms)
{
    Q_UNUSED(previousResults)
    return GetInitialResultSet(terms);
}

QList<QVariantMap> GnomeSearchAdaptor::GetResultMetas(const QStringList &identifiers)
{
    QList<QVariantMap> metas;
    for (const auto &id : identifiers) {
        const auto entry = m_search->entry(id);
        if (!entry)
            continue;
        QVariantMap meta{{u"id"_s, entry->id}, {u"name"_s, entry->title}, {u"gicon"_s, entry->icon}};
        if (!entry->subtitle.isEmpty())
            meta.insert(u"description"_s, entry->subtitle);
        metas.append(meta);
    }
    return metas;
}

void GnomeSearchAdaptor::ActivateResult(const QString &identifier, const QStringList &terms, uint timestamp)
{
    Q_UNUSED(timestamp)
    Q_EMIT m_search->activated(identifier, terms.join(u' '));
}

void GnomeSearchAdaptor::LaunchSearch(const QStringList &terms, uint timestamp)
{
    Q_UNUSED(timestamp)
    Q_EMIT m_search->activated(u"search:"_s + terms.join(u' '), terms.join(u' '));
}

} // namespace ncp::platform
