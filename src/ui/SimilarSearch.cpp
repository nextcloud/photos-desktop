// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SimilarSearch.h"

#include "CullModelsShared.h"

using namespace Qt::StringLiterals;

namespace ncp::ui {

using namespace CullModelsShared;

SimilarSearch::SimilarSearch(QObject *parent) : QObject(parent)
{
    m_again.setSingleShot(true);
    connect(&m_again, &QTimer::timeout, this, &SimilarSearch::search);
}

SimilarSearch::~SimilarSearch()
{
    if (m_service)
        m_service->setFill(false);
}

void SimilarSearch::setSession(core::Session *session)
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
        connect(m_service, &core::SimilarService::searchFinished, this,
                [this](const core::SimilarService::Result &result) {
                    if (result.source != m_fileId)
                        return;
                    m_searching = false;
                    if (!result.waiting) {
                        m_result = result;
                        m_key = idKey(result.ids);
                    }
                    Q_EMIT resultChanged();
                    // While the index is incomplete the search runs again (Apple: every 6 s); a photo whose preview is
                    // being fetched is tried again sooner.
                    if (result.waiting)
                        m_again.start(1500);
                    else if (result.compared < result.total)
                        m_again.start(6000);
                });
    }
    Q_EMIT sessionChanged();
    search();
}

void SimilarSearch::setFileId(qint64 fileId)
{
    if (m_fileId == fileId)
        return;
    m_fileId = fileId;
    m_result = {};
    m_key.clear();
    Q_EMIT fileIdChanged();
    Q_EMIT resultChanged();
    search();
}

void SimilarSearch::search()
{
    if (!m_service || m_fileId <= 0)
        return;
    m_searching = true;
    Q_EMIT resultChanged();
    m_service->search(m_fileId);
}

QVariantList SimilarSearch::others() const
{
    QVariantList list;
    if (m_result.best == 0)
        return list;
    for (const auto id : m_result.moment)
        if (id != m_result.best)
            list << id;
    return list;
}

} // namespace ncp::ui
