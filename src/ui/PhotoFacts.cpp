// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhotoFacts.h"

#include "core/InsightsService.h"
#include "store/CullStore.h"
#include "store/DiscoverStore.h"

#include <QLoggingCategory>

using namespace Qt::StringLiterals;

namespace ncp::ui {

Q_LOGGING_CATEGORY(lcPhotoFacts, "ncp.ui.photofacts")

PhotoFacts::PhotoFacts(QObject *parent) : QObject(parent)
{
    // A sync commits often: one reload for a burst of changes.
    m_coalesce.setSingleShot(true);
    m_coalesce.setInterval(150);
    connect(&m_coalesce, &QTimer::timeout, this, [this] {
        if (m_mediaDirty) {
            m_mediaDirty = false;
            ++m_mediaRevision;
            Q_EMIT mediaRevisionChanged();
        }
        reload();
    });
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (!m_session || path != m_session->databasePath())
                    return;
                static const QSet<QString> watched{u"album"_s, u"albumItem"_s, u"person"_s,      u"personItem"_s,
                                                   u"tag"_s,   u"tagItem"_s,   u"insightsExif"_s};
                const bool media = tables.contains(u"media"_s);
                if (media)
                    m_mediaDirty = true;
                // Not restarted while it runs: a long sync would otherwise never let it fire.
                if ((media || (m_fileId > 0 && tables.intersects(watched))) && !m_coalesce.isActive())
                    m_coalesce.start();
            });
}

void PhotoFacts::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    disconnect(m_facts);
    if (auto *insights = core::InsightsService::of(session)) {
        m_facts = connect(insights, &core::InsightsService::factsChanged, this, [this](FileId fileId) {
            if (fileId == m_fileId)
                reload();
        });
    }
    Q_EMIT sessionChanged();
    reload();
}

void PhotoFacts::setFileId(qint64 fileId)
{
    if (m_fileId == fileId)
        return;
    m_fileId = fileId;
    Q_EMIT fileIdChanged();
    reload();
}

void PhotoFacts::reload()
{
    m_camera.clear();
    m_lens.clear();
    m_exposure.clear();
    m_albums.clear();
    m_people.clear();
    m_tags.clear();
    if (m_session && m_fileId > 0) {
        try {
            auto &store = m_session->store();
            if (const auto facts = store::CullStore(store).exif(m_fileId)) {
                m_camera = facts->camera.value_or(QString());
                m_lens = facts->lens.value_or(QString());
            }
            // Formats the line, or reads the photo's EXIF from the server once (factsChanged follows).
            if (auto *insights = core::InsightsService::of(m_session))
                m_exposure = insights->exposureLine(m_fileId);
            const auto memberships = store::DiscoverStore(store).memberships(m_fileId);
            for (const auto &album : memberships.albums)
                m_albums.append(QVariantMap{{u"albumId"_s, album.id}, {u"title"_s, album.title}});
            for (const auto &person : memberships.people)
                m_people.append(QVariantMap{{u"name"_s, person.name}, {u"isNamed"_s, person.isNamed()}});
            for (const auto &tag : memberships.tags) {
                // The server's colour has no '#' ("ff0000"); QML needs one (as TagModel's ColorRole).
                const QString color = tag.color.isEmpty() || tag.color.startsWith(u'#') ? tag.color : u'#' + tag.color;
                m_tags.append(QVariantMap{{u"tagId"_s, tag.id}, {u"name"_s, tag.name}, {u"color"_s, color}});
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcPhotoFacts) << error.message();
        }
    }
    Q_EMIT changed();
}

} // namespace ncp::ui
