// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "DesktopSearchProvider.h"

#include "AppLockController.h"
#include "domain/FuzzyMatch.h"

#ifdef NCP_HAVE_LINUX_DBUS
#include "platform/linux/DesktopSearch.h"
#endif

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::ui {

DesktopSearchProvider::DesktopSearchProvider(QObject *parent)
    : QObject(parent)
{
#ifdef NCP_HAVE_LINUX_DBUS
    m_search = new platform::DesktopSearch(
        [this](const QString &query) {
            QList<platform::DesktopSearchEntry> result;
            for (const auto &entry : search(query))
                result.append({entry.id, entry.title, entry.subtitle, entry.icon, entry.relevance});
            return result;
        },
        this);
    m_available = m_search->registerOnBus();
    connect(m_search, &platform::DesktopSearch::activated, this, [this](const QString &id, const QString &query) {
        const QString kind = id.section(u':', 0, 0);
        const QString key = id.section(u':', 1);
        Q_EMIT activated(kind == u"smart" ? u"smartAlbum"_s : kind, key, query);
    });
#endif
}

void DesktopSearchProvider::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    m_vocabulary.setSession(session);
    Q_EMIT sessionChanged();
}

QList<DesktopSearchProvider::Entry> DesktopSearchProvider::search(const QString &query) const
{
    // Nothing while locked (SPEC §10).
    const QString trimmed = query.trimmed();
    if (!m_session || AppLockController::instance()->locked() || trimmed.size() < 2)
        return {};
    const QStringList typed = domain::FuzzyMatch::words(trimmed);
    QList<Entry> found;
    auto consider = [&](const QString &id, const QString &title, const QString &subtitle, const QString &icon) {
        if (const auto score = domain::FuzzyMatch::scoreWords(typed, title))
            found.append({id, title, subtitle, icon, std::min(1.0, *score)});
    };
    const auto &vocabulary = m_vocabulary.vocabulary();
    for (const auto &album : vocabulary.albums)
        consider(u"album:"_s + album.id, album.title, tr("Album"), u"folder-pictures"_s);
    try {
        for (const auto &smart : store::Discover::smartAlbums(m_session->store().db()))
            consider(u"smart:"_s + smart.id, smart.name, tr("Smart Album"), u"folder-saved-search"_s);
    } catch (const store::SqlError &) {
    }
    for (const auto &place : vocabulary.places)
        consider(u"place:"_s + place, place, tr("Place"), u"mark-location"_s);
    std::stable_sort(found.begin(), found.end(), [](const Entry &a, const Entry &b) { return a.relevance > b.relevance; });
    found = found.mid(0, 8);
    found.append({u"search:"_s + trimmed, tr("Search Photos for “%1”").arg(trimmed), tr("Nextcloud Photos"), u"system-search"_s, 0.3});
    return found;
}

QStringList DesktopSearchProvider::searchTitles(const QString &query) const
{
    QStringList titles;
    for (const auto &entry : search(query))
        titles.append(entry.title);
    return titles;
}

} // namespace ncp::ui
