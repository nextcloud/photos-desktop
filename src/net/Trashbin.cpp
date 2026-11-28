// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Trashbin.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::net {

Trashbin::Trashbin(ServerConnection connection, CancelTokenPtr cancel)
    : m_dav(std::move(connection), std::move(cancel))
{
}

QString Trashbin::trashPath() const
{
    return u"trashbin/"_s + m_dav.connection().userId + u"/trash/"_s;
}

QList<dav::QName> Trashbin::properties()
{
    using namespace dav::prop;
    return {trashbinFilename, trashbinOriginalLocation, trashbinDeletionTime, contentType, contentLength, fileId, hasPreview,
            resourceType};
}

std::vector<TrashItem> Trashbin::parse(const std::vector<dav::Resource> &resources)
{
    using namespace dav::prop;
    std::vector<TrashItem> items;
    for (const auto &resource : resources) {
        if (resource.isCollection())
            continue;
        TrashItem item;
        item.mimeType = resource.string(contentType).value_or(QString()).section(u';', 0, 0).trimmed().toLower();
        if (!MimeTypes::kindOf(item.mimeType))
            continue;
        item.fileId = resource.toInt64(fileId).value_or(0);
        item.trashName = resource.lastPathComponent();
        item.name = resource.string(trashbinFilename).value_or(item.trashName);
        item.originalLocation = resource.string(trashbinOriginalLocation).value_or(QString());
        item.deletedAt = resource.toDouble(trashbinDeletionTime).value_or(0);
        item.size = resource.toInt64(contentLength).value_or(0);
        item.hasPreview = resource.toBool(hasPreview).value_or(true);
        if (item.fileId == 0 || item.trashName.isEmpty())
            continue;
        items.push_back(item);
    }
    std::stable_sort(items.begin(), items.end(), [](const TrashItem &a, const TrashItem &b) { return a.deletedAt > b.deletedAt; });
    return items;
}

std::vector<TrashItem> Trashbin::list() const
{
    return parse(m_dav.propfind(m_dav.connection().davUrl(trashPath()), 1, properties()));
}

void Trashbin::restore(const TrashItem &item) const
{
    const QString user = m_dav.connection().userId;
    // `Overwrite: T` as the web does: the restore collection answers 412 to `F`. The server itself never overwrites a
    // file at the original place; it restores under another name.
    m_dav.move(m_dav.connection().davUrl(trashPath() + item.trashName),
               m_dav.connection().davUrl(u"trashbin/"_s + user + u"/restore/"_s + item.trashName), true);
}

void Trashbin::remove(const TrashItem &item) const
{
    m_dav.remove(m_dav.connection().davUrl(trashPath() + item.trashName));
}

void Trashbin::empty() const
{
    m_dav.remove(m_dav.connection().davUrl(trashPath()));
}

QUrl Trashbin::previewUrl(FileId fileId, int size) const
{
    QUrlQuery query;
    query.addQueryItem(u"fileId"_s, QString::number(fileId));
    query.addQueryItem(u"x"_s, QString::number(size));
    query.addQueryItem(u"y"_s, QString::number(size));
    return m_dav.connection().url(u"index.php/apps/files_trashbin/preview"_s, query);
}

} // namespace ncp::net
