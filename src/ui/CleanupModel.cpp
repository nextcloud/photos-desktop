// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CleanupModel.h"

#include "Models.h"
#include "domain/Cleanup.h"
#include "store/AccountStore.h"

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QThreadStorage>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcCleanup, "ncp.cleanup")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
store::AccountStore &reader(const QString &path)
{
    static QThreadStorage<QHash<QString, store::AccountStore *>> storage;
    auto &map = storage.localData();
    auto *found = map.value(path);
    if (!found) {
        found = new store::AccountStore(path, store::Database::Mode::ReadOnly);
        map.insert(path, found);
    }
    return *found;
}

QString reasonText(domain::Duplicates::KeepReason reason)
{
    switch (reason) {
    case domain::Duplicates::KeepReason::Favorite:
        return QCoreApplication::translate("CleanupModel", "Favourite");
    case domain::Duplicates::KeepReason::OwnFile:
        return QCoreApplication::translate("CleanupModel", "Your own file");
    case domain::Duplicates::KeepReason::Oldest:
        return QCoreApplication::translate("CleanupModel", "Oldest");
    case domain::Duplicates::KeepReason::FirstByPath:
        break;
    }
    return QCoreApplication::translate("CleanupModel", "Suggested");
}

QVariantMap itemMap(const MediaItem &item)
{
    const QString folder = item.directory();
    return {{u"fileId"_s, item.fileId},
            {u"name"_s, item.name},
            {u"folder"_s, folder.isEmpty() || folder == u"/" ? QCoreApplication::translate("CleanupModel", "Top folder")
                                                             : folder.mid(folder.startsWith(u'/') ? 1 : 0)},
            {u"size"_s, double(item.size)},
            {u"isVideo"_s, item.kind == MediaKind::Video},
            {u"canDelete"_s, item.permissions.canDelete()},
            {u"preview"_s, previewUrl(item.fileId, item.etag, 256, item.mimeType, {}, item.hasPreview)}};
}
} // namespace

struct CleanupModel::Result
{
    QVariantList duplicates, largeVideos, screenshots;
    double duplicateBytes = 0, largeVideoBytes = 0, screenshotBytes = 0, totalBytes = 0;
    int duplicateCopies = 0;
};

CleanupModel::CleanupModel(QObject *parent)
    : QObject(parent)
{
}

void CleanupModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

CleanupModel::Result CleanupModel::compute(const QString &databasePath)
{
    Result result;
    auto &store = reader(databasePath);
    auto ids = [&](const QString &sql, const QList<store::SqlValue> &args = {}) {
        QList<FileId> list;
        auto statement = store.db().prepare(sql);
        for (int i = 0; i < args.size(); ++i)
            statement.bind(i + 1, args[i]);
        while (statement.step())
            list.append(statement.int64(0));
        return list;
    };
    QList<std::pair<FileId, qint64>> freeable;

    // 1. Duplicates: only items that share size, capture second and pixel size with another (Apple's query).
    const auto duplicateIds = ids(
        u"WITH visible AS (SELECT fileId, size, CAST(capturedAt AS INTEGER) AS second, width, height FROM media "
        u"WHERE isLivePhotoVideo = 0 AND isArchived = 0 AND size > 0 AND capturedAt IS NOT NULL AND width IS NOT NULL "
        u"AND height IS NOT NULL), keys AS (SELECT size, second, width, height FROM visible GROUP BY size, second, width, "
        u"height HAVING count(*) >= 2) SELECT visible.fileId FROM visible JOIN keys USING (size, second, width, height)"_s);
    const auto duplicateItems = store.items(duplicateIds);
    QHash<FileId, const MediaItem *> byId;
    for (const auto &item : duplicateItems)
        byId.insert(item.fileId, &item);
    for (const auto &group : domain::Duplicates::groups(duplicateItems)) {
        std::vector<MediaItem> copies;
        for (const FileId id : group.items) {
            if (const auto *item = byId.value(id))
                copies.push_back(*item);
        }
        const auto keeper = domain::Duplicates::keeper(copies);
        if (copies.size() < 2 || !keeper)
            continue;
        QVariantList list;
        bool anyDeletable = false;
        for (const auto &copy : copies) {
            QVariantMap map = itemMap(copy);
            const bool keep = copy.fileId == keeper->fileId;
            map.insert(u"keep"_s, keep);
            map.insert(u"reason"_s, keep ? reasonText(keeper->reason) : QString());
            if (!keep && copy.permissions.canDelete()) {
                anyDeletable = true;
                freeable.append({copy.fileId, copy.size});
                result.duplicateBytes += double(copy.size);
                ++result.duplicateCopies;
            }
            list.append(map);
        }
        if (anyDeletable && result.duplicates.size() < maxListed)
            result.duplicates.append(QVariantMap{{u"id"_s, group.id}, {u"wasted"_s, double(group.wastedBytes)}, {u"copies"_s, list}});
    }

    // 2. and 3. Free up space: videos, PNGs and images named like screenshots; the rules decide (Apple's query).
    QStringList likes;
    QList<store::SqlValue> args;
    for (const auto &pattern : domain::Cleanup::screenshotLikePatterns()) {
        likes.append(u"name LIKE ?"_s);
        args.append(pattern);
    }
    const auto candidateIds = ids(u"SELECT fileId FROM media WHERE isLivePhotoVideo = 0 AND isArchived = 0 AND (kind = 'video' "
                                  u"OR (kind = 'image' AND (lower(mimeType) = 'image/png' OR "_s +
                                      likes.join(u" OR "_s) + u")))"_s,
                                  args);
    for (const auto &candidates : domain::Cleanup::candidates(store.items(candidateIds))) {
        const bool videos = candidates.category == domain::Cleanup::Category::LargeVideos;
        QVariantList &list = videos ? result.largeVideos : result.screenshots;
        double &bytes = videos ? result.largeVideoBytes : result.screenshotBytes;
        for (const auto &item : candidates.items) {
            if (list.size() < maxListed)
                list.append(itemMap(item));
            bytes += double(item.size);
            freeable.append({item.fileId, item.size});
        }
    }
    // Screenshots and recordings together, largest first.
    std::stable_sort(result.screenshots.begin(), result.screenshots.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(u"size"_s).toDouble() > b.toMap().value(u"size"_s).toDouble();
    });
    result.totalBytes = double(domain::cleanUpBytes(freeable));
    return result;
}

void CleanupModel::reload()
{
    if (!m_session)
        return;
    if (m_loading) {
        m_again = true;
        return;
    }
    m_loading = true;
    Q_EMIT changed();
    const QString path = m_session->databasePath();
    auto future = QtConcurrent::run([path]() -> Result {
        try {
            return compute(path);
        } catch (const store::SqlError &error) {
            qCWarning(lcCleanup) << error.message();
            return {};
        }
    });
    future.then(this, [this](const Result &result) {
        m_loading = false;
        m_duplicates = result.duplicates;
        m_largeVideos = result.largeVideos;
        m_screenshots = result.screenshots;
        m_duplicateBytes = result.duplicateBytes;
        m_duplicateCopies = result.duplicateCopies;
        m_largeVideoBytes = result.largeVideoBytes;
        m_screenshotBytes = result.screenshotBytes;
        m_totalBytes = result.totalBytes;
        Q_EMIT changed();
        if (m_again) {
            m_again = false;
            reload();
        }
    });
}

void CleanupModel::deleteFiles(const QVariantList &fileIds)
{
    if (!m_session || fileIds.isEmpty())
        return;
    // Applied to the index at once (the outbox sends the deletes), so the sections can be read again right away.
    m_session->deleteItems(fileIds);
    reload();
}

} // namespace ncp::ui
