// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Show Similar" and Clean up's "Similar shots" for one account (SPEC-2026-11-27 §7.1 row §15.5, §9; Apple §15.5,
// §19.3): the fingerprints (`domain::Similarity`) are made in the background from the 256 px previews already in the
// disk cache, a few at a time with pauses, and kept per photo version (`similarPrint`). While a screen that needs them
// is open
// ("fill"), missing previews are asked for at the lowest priority so the index completes. Never uploaded. One per
// session, created on first use as its child.
// Ported in spirit from photos-apple: PhotosCore/SimilarIndexing.swift, SimilarityIndex.swift (classic fingerprints
// instead of Vision feature prints, SPEC-2026-11-27 §9).

#pragma once

#include "Session.h"
#include "domain/Similar.h"
#include "store/CullStore.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <memory>
#include <optional>

namespace ncp::core {

class SimilarService : public QObject
{
    Q_OBJECT

public:
    static SimilarService *of(Session *session);
    /// 8-bit RGBA pixels of a picture, as the domain code reads them.
    static domain::CullPixels pixels(const QImage &image);

    int analysed() const { return m_analysed; }
    int total() const { return m_total; }
    bool indexing() const { return m_running; }

    /// While true, missing previews are fetched so that every photo gets analysed (screens that show results).
    void setFill(bool fill);

    struct Result
    {
        FileId source = 0;
        /// Most alike first, the source not included.
        QList<FileId> ids;
        QList<double> scores;
        /// The source's moment: alike shots in a chain no more than 10 minutes apart (time order, source included).
        QList<FileId> moment;
        /// The moment's best shot (a favourite, else the sharpest, else the middle one); 0 when the moment is one shot.
        FileId best = 0;
        int compared = 0;
        int total = 0;
        /// The source has no fingerprint yet (its preview is being fetched): the search is tried again.
        bool waiting = false;
    };
    /// Searches from a photo (answers with `searchFinished`).
    void search(FileId fileId);
    /// Series of shots across the library for Clean up (answers with `groupsReady`).
    void findGroups();

Q_SIGNALS:
    void progressChanged();
    void searchFinished(const ncp::core::SimilarService::Result &result);
    void groupsReady(const std::vector<ncp::domain::SimilarShots::Group> &groups);

private:
    explicit SimilarService(Session *session);
    void tick();

    QPointer<Session> m_session;
    QTimer m_timer;
    bool m_running = false;
    int m_fill = 0;
    int m_analysed = 0;
    int m_total = 0;
    int m_idleTicks = 0;
    /// The prints of the library (shared with workers; replaced when the index changed).
    std::shared_ptr<const std::vector<store::CullStore::PrintRow>> m_prints;
    /// Counts changes of the index; `m_prints` is current while it was read at the same count (a change that arrives
    /// while a search reads the prints leaves the cache stale).
    quint64 m_printsGeneration = 0;
    std::optional<quint64> m_printsReadAt;
    /// `similarPrint` rows of photos no longer in the index are removed at the next tick.
    bool m_pruneDue = true;
    /// Previews asked for by the indexer (a failure marks the photo as not analysable).
    QSet<QString> m_requested;
};

} // namespace ncp::core

Q_DECLARE_METATYPE(ncp::core::SimilarService::Result)
