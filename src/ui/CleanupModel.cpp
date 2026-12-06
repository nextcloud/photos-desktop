// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CleanupModel.h"

#include "core/CleanupScan.h"
#include "PreviewUrl.h"
#include "store/Readers.h"

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcCleanup, "ncp.cleanup")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {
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
    const auto scan = core::CleanupScan::scan(store::threadReader(databasePath), maxListed);
    for (const auto &group : scan.duplicates) {
        QVariantList list;
        for (const auto &copy : group.copies) {
            QVariantMap map = itemMap(copy.item);
            map.insert(u"keep"_s, copy.keep);
            map.insert(u"reason"_s, copy.keep ? reasonText(copy.reason) : QString());
            list.append(map);
        }
        result.duplicates.append(
            QVariantMap{{u"id"_s, group.id}, {u"wasted"_s, double(group.wastedBytes)}, {u"copies"_s, list}});
    }
    for (const auto &item : scan.largeVideos)
        result.largeVideos.append(itemMap(item));
    for (const auto &item : scan.screenshots)
        result.screenshots.append(itemMap(item));
    result.duplicateBytes = scan.duplicateBytes;
    result.duplicateCopies = scan.duplicateCopies;
    result.largeVideoBytes = scan.largeVideoBytes;
    result.screenshotBytes = scan.screenshotBytes;
    result.totalBytes = scan.totalBytes;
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
