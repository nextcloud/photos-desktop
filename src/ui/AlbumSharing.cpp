// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "AlbumSharing.h"

#include "domain/DeepLink.h"
#include "domain/Sharing.h"
#include "net/Sharing.h"
#include "store/Sqlite.h"

#include <QtConcurrent/QtConcurrentRun>

using namespace Qt::StringLiterals;

namespace ncp::ui {

AlbumShareModel::AlbumShareModel(QObject *parent)
    : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(300);
    connect(&m_debounce, &QTimer::timeout, this, &AlbumShareModel::runSearch);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() &&
                    (tables.contains(u"album"_s) || tables.contains(u"operation"_s)))
                    reload();
            });
}

void AlbumShareModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void AlbumShareModel::setAlbumId(const QString &albumId)
{
    if (m_albumId == albumId)
        return;
    m_albumId = albumId;
    Q_EMIT albumIdChanged();
    reload();
}

void AlbumShareModel::reload()
{
    m_collaborators.clear();
    m_people.clear();
    m_hasLink = false;
    m_linkUrl.clear();
    m_title.clear();
    m_pending = false;
    if (m_session && !m_albumId.isEmpty()) {
        try {
            if (const auto album = m_session->store().album(m_albumId)) {
                m_title = album->title;
                m_collaborators = album->collaborators;
            }
            m_pending = m_session->store()
                            .db()
                            .scalar(u"SELECT 1 FROM operation WHERE kind = 'albumCollaborators' AND state = 'pending' "
                                    u"AND json_extract(payload, '$.albumId') = ? LIMIT 1"_s,
                                    {m_albumId})
                            .has_value();
        } catch (const store::SqlError &) {
        }
    }
    for (const auto &c : m_collaborators) {
        if (c.type == Collaborator::Kind::PublicLink) {
            m_hasLink = true;
            // The server makes a 32-character token; until it is read back the link has none.
            if (c.id.size() == 32)
                m_linkUrl = domain::PublicLink::url(m_session->serverUrl(), c.id);
            continue;
        }
        m_people.append(QVariantMap{{u"id"_s, c.id},
                                    {u"label"_s, c.label.isEmpty() ? c.id : c.label},
                                    {u"type"_s, int(c.type)},
                                    {u"isGroup"_s, c.type == Collaborator::Kind::Group}});
    }
    Q_EMIT changed();
}

void AlbumShareModel::search(const QString &text)
{
    m_term = text.trimmed();
    if (m_term.isEmpty()) {
        ++m_generation;
        m_debounce.stop();
        m_results.clear();
        m_searching = false;
        m_searchError.clear();
        Q_EMIT resultsChanged();
        return;
    }
    m_debounce.start();
}

void AlbumShareModel::runSearch()
{
    if (!m_session || m_term.isEmpty())
        return;
    const auto generation = ++m_generation;
    m_searching = true;
    Q_EMIT resultsChanged();
    const auto connection = m_session->connection();
    const QString term = m_term;
    auto future = QtConcurrent::run([connection, term]() -> std::pair<std::vector<net::Sharee>, QString> {
        try {
            return {net::ShareeSearch::search(net::OcsClient(connection), term), {}};
        } catch (const net::NetworkError &error) {
            return {{}, error.description()};
        }
    });
    future.then(this, [this, generation](const std::pair<std::vector<net::Sharee>, QString> &result) {
        if (generation != m_generation)
            return;
        m_searching = false;
        m_searchError = result.second;
        m_results.clear();
        QSet<QString> present;
        for (const auto &c : m_collaborators)
            present.insert(domain::Sharing::key(c));
        for (const auto &sharee : result.first) {
            m_results.append(QVariantMap{{u"id"_s, sharee.id},
                                         {u"label"_s, sharee.label},
                                         {u"detail"_s, sharee.detail},
                                         {u"isGroup"_s, sharee.isGroup},
                                         {u"type"_s, int(sharee.collaborator().type)},
                                         {u"added"_s, present.contains(domain::Sharing::key(sharee.collaborator()))}});
        }
        Q_EMIT resultsChanged();
    });
}

void AlbumShareModel::write(const QList<Collaborator> &desired)
{
    if (!m_session || m_albumId.isEmpty())
        return;
    QVariantList list;
    for (const auto &c : desired)
        list.append(QVariantMap{{u"id"_s, c.id}, {u"label"_s, c.label}, {u"type"_s, int(c.type)}});
    m_session->setAlbumCollaborators(m_albumId, list);
}

void AlbumShareModel::add(const QVariantMap &sharee)
{
    const Collaborator c{sharee.value(u"id"_s).toString(), sharee.value(u"label"_s).toString(),
                         Collaborator::Kind(sharee.value(u"type"_s).toInt())};
    if (c.id.isEmpty())
        return;
    for (const auto &existing : m_collaborators) {
        if (domain::Sharing::key(existing) == domain::Sharing::key(c))
            return;
    }
    auto desired = m_collaborators;
    desired.append(c);
    write(desired);
}

void AlbumShareModel::remove(int type, const QString &id)
{
    QList<Collaborator> desired;
    for (const auto &c : m_collaborators) {
        if (!(int(c.type) == type && c.id == id))
            desired.append(c);
    }
    write(desired);
}

void AlbumShareModel::createLink()
{
    if (m_hasLink)
        return;
    auto desired = m_collaborators;
    desired.append({QString(), tr("Public link"), Collaborator::Kind::PublicLink});
    write(desired);
}

void AlbumShareModel::removeLink()
{
    QList<Collaborator> desired;
    for (const auto &c : m_collaborators) {
        if (c.type != Collaborator::Kind::PublicLink)
            desired.append(c);
    }
    write(desired);
}

} // namespace ncp::ui
