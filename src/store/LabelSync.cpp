// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LabelSync.h"

#include "DiscoverStore.h"

#include <QLoggingCategory>

Q_LOGGING_CATEGORY(lcLabels, "ncp.labels")

using namespace Qt::StringLiterals;

namespace ncp::store {

namespace Key {
const QString refreshedAt = u"labelsRefreshedAt"_s;
const QString fullRefreshAt = u"labelsFullRefreshAt"_s;
} // namespace Key

bool LabelSync::hasPendingOperations()
{
    return m_store.db().scalar(u"SELECT count(*) FROM operation WHERE state = 'pending'"_s).value_or(0).toInt() > 0;
}

bool LabelSync::isDue(double now)
{
    if (hasPendingOperations())
        return false;
    return now - m_store.syncDouble(Key::refreshedAt).value_or(0) >= interval;
}

int LabelSync::refresh(bool tags, bool people, const QString &peopleKey, double now)
{
    const bool full = now - m_store.syncDouble(Key::fullRefreshAt).value_or(0) >= fullInterval;
    int changed = 0;
    if (tags)
        changed += refreshTags(full);
    if (people)
        changed += refreshPeople(peopleKey, full);
    m_store.setSyncValue(Key::refreshedAt, QString::number(now, 'f', 0));
    if (full)
        m_store.setSyncValue(Key::fullRefreshAt, QString::number(now, 'f', 0));
    qCInfo(lcLabels) << "labels refreshed" << (full ? "(full):" : "(changed only):") << changed << "read again";
    return changed;
}

int LabelSync::refreshTags(bool full)
{
    const auto server = m_api.tagsInUse();
    DiscoverStore labels(m_store);
    const auto stored = labels.storedTagCounts();
    std::vector<TagRow> rows;
    for (const auto &tag : server) {
        rows.push_back({tag.id, tag.name, tag.isUserVisible, tag.isUserAssignable, tag.canAssign, tag.itemCount,
                        tag.coverFileId, tag.color});
    }
    labels.replaceTagsInUse(rows);
    int count = 0;
    for (const auto &tag : server) {
        if (!full && stored.value(tag.id, -1) == tag.itemCount)
            continue;
        labels.setTagMembers(tag.id, m_api.tagMemberIds(tag.id));
        ++count;
    }
    return count;
}

int LabelSync::refreshPeople(const QString &key, bool full)
{
    const auto server = m_api.people(key);
    DiscoverStore labels(m_store);
    const auto stored = labels.storedPersonCounts();
    const auto withoutBoxes = labels.peopleWithoutBoxes(); // testdata
    std::vector<PersonRow> rows;
    for (const auto &person : server)
        rows.push_back({person.name, person.itemCount, person.coverFileId, person.coverBox});
    labels.replacePeople(rows);
    int count = 0;
    for (const auto &row : rows) {
        if (!row.isNamed() || (!full && stored.value(row.name, -1) == row.itemCount && !withoutBoxes.contains(row.name)))
            continue;
        std::vector<PersonMember> members;
        for (const auto &photo : m_api.personPhotos(row.name, key))
            members.push_back({photo.detectionId, photo.childName, photo.item.fileId, photo.box});
        labels.setPersonMembers(row.name, members);
        ++count;
    }
    return count;
}

} // namespace ncp::store
