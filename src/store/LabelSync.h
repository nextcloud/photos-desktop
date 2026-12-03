// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Copies tag and people memberships from the server into the local store (Apple §7.10, SR-3), for tag and person
// pages without a connection and for the search. Cheap on repeated runs: one listing of the tags (and one of the
// people); the files of a tag or person are read again only when its count changed, or on the daily full refresh.
// File ids only, never metadata. Blocking; for worker threads.
// Ported from photos-apple: PhotosStore/Sync/LabelSync.swift.

#pragma once

#include "AccountStore.h"
#include "net/LabelsApi.h"

namespace ncp::store {

class LabelSync
{
public:
    LabelSync(AccountStore &store, const net::LabelsApi &api)
        : m_store(store)
        , m_api(api)
    {
    }

    /// The shortest time between two refreshes, and between two full ones (seconds).
    static constexpr double interval = 30 * 60;
    static constexpr double fullInterval = 24 * 3600;

    /// Whether a refresh is due. Never while changes wait in the outbox: a tag added there must not be taken away by a
    /// listing made before it reached the server.
    bool isDue(double now);
    bool hasPendingOperations();
    /// Whether tag assignments wait in the outbox (for one tag, or for any).
    bool hasPendingTagOperations(std::optional<qint64> tagId = std::nullopt);

    /// Reads tags (and, with `people`, the people with the Recognize key `peopleKey`) and the memberships that changed.
    /// Returns how many tags and people had their files read. Throws `net::NetworkError`.
    int refresh(bool tags, bool people, const QString &peopleKey, double now);

    int refreshTags(bool full);
    /// Unnamed clusters are listed but their photos are not read here (nobody searches for a number).
    int refreshPeople(const QString &key, bool full);

private:
    AccountStore &m_store;
    const net::LabelsApi &m_api;
};

} // namespace ncp::store
