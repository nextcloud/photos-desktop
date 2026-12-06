// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SimilarShotsModel.h"

#include "CullModelsShared.h"
#include "PreviewUrl.h"

using namespace Qt::StringLiterals;

namespace ncp::ui {

using namespace CullModelsShared;

SimilarShotsModel::SimilarShotsModel(QObject *parent) : QObject(parent) {}

SimilarShotsModel::~SimilarShotsModel()
{
    if (m_service)
        m_service->setFill(false);
}

void SimilarShotsModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_service) {
        disconnect(m_service, nullptr, this, nullptr);
        m_service->setFill(false);
    }
    m_session = session;
    m_service = core::SimilarService::of(session);
    if (m_service) {
        m_service->setFill(true);
        connect(m_service, &core::SimilarService::progressChanged, this, [this] {
            Q_EMIT progressChanged();
            // New prints can make new series: read them again every 48 photos and at the end.
            const int analysed = m_service->analysed();
            if (!m_loading && (analysed == m_service->total() || analysed - m_lastAnalysed >= 48))
                reload();
        });
        connect(m_service, &core::SimilarService::groupsReady, this,
                [this](const std::vector<domain::SimilarShots::Group> &groups) {
                    m_loading = false;
                    m_groups.clear();
                    m_bytes = 0;
                    for (const auto &g : groups) {
                        m_bytes += double(g.bytes);
                        if (m_groups.size() >= maxGroups)
                            continue;
                        // The tiles: each file with its preview, shot by shot.
                        QVariantList items;
                        if (m_session) {
                            for (qsizetype shot = 0; shot < g.shots.size(); ++shot) {
                                for (const auto id : g.shots[shot]) {
                                    const auto item = m_session->store().item(id);
                                    if (!item)
                                        continue;
                                    items << QVariantMap{
                                        {u"fileId"_s, id},
                                        {u"shot"_s, int(shot)},
                                        {u"name"_s, item->name},
                                        {u"size"_s, double(item->size)},
                                        {u"canDelete"_s, item->isOwnStorage() || item->permissions.canDelete()},
                                        {u"preview"_s,
                                         previewUrl(id, item->etag, 256, item->mimeType, {}, item->hasPreview)}};
                                }
                            }
                        }
                        QVariantList shots;
                        for (const auto &shot : g.shots)
                            shots << idList(shot);
                        const QString reason =
                            g.reason == domain::SimilarShots::Group::Reason::Favorite   ? tr("Favorite")
                            : g.reason == domain::SimilarShots::Group::Reason::Sharpest ? tr("Sharpest")
                                                                                        : tr("Middle of the series");
                        m_groups << QVariantMap{{u"id"_s, g.ids.isEmpty() ? g.best : g.ids.first()},
                                                {u"ids"_s, idList(g.ids)},
                                                {u"shots"_s, shots},
                                                {u"best"_s, g.best},
                                                {u"kept"_s, idList(g.kept)},
                                                {u"others"_s, idList(g.others)},
                                                {u"bytes"_s, double(g.bytes)},
                                                {u"reason"_s, reason},
                                                {u"items"_s, items}};
                    }
                    Q_EMIT changed();
                });
    }
    Q_EMIT sessionChanged();
    Q_EMIT progressChanged();
    reload();
}

void SimilarShotsModel::reload()
{
    if (!m_service)
        return;
    m_lastAnalysed = m_service->analysed();
    m_loading = true;
    Q_EMIT changed();
    m_service->findGroups();
}

} // namespace ncp::ui
