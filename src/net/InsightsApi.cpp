// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "InsightsApi.h"

using namespace Qt::StringLiterals;

namespace ncp::net {

namespace InsightsParser {

QHash<QString, QString> exifTags(const dav::Resource &resource)
{
    QHash<QString, QString> tags;
    for (const auto &property : {dav::prop::metadataIfd0, dav::prop::metadataExif}) {
        const auto *node = resource.node(property);
        if (!node)
            continue;
        for (const auto &child : node->children) {
            // Values that are not UTF-8 come as `base64:…`; none of the tags Insights reads are such.
            if (child.value.startsWith(u"base64:"))
                continue;
            tags.insert(child.name.name, child.value);
        }
    }
    return tags;
}

dav::Search search(const ServerConnection &connection, const QList<FileId> &fileIds)
{
    dav::Search search;
    search.select = {dav::prop::fileId, dav::prop::etag, dav::prop::metadataExif, dav::prop::metadataIfd0};
    search.scopes = {{connection.filesHref(u"/"_s), u"infinity"_s}};
    std::vector<dav::Condition> ids;
    for (const auto id : fileIds)
        ids.push_back(dav::Condition::eq(dav::prop::fileId, QString::number(id)));
    search.condition = ids.size() == 1 ? ids.front() : dav::Condition::any(std::move(ids));
    return search;
}

} // namespace InsightsParser

InsightsApi::InsightsApi(ServerConnection connection, CancelTokenPtr cancel)
    : m_dav(std::move(connection), std::move(cancel))
{
}

std::map<FileId, QHash<QString, QString>> InsightsApi::exif(const QList<FileId> &fileIds) const
{
    std::map<FileId, QHash<QString, QString>> result;
    if (fileIds.isEmpty())
        return result;
    for (const auto &resource : m_dav.search(InsightsParser::search(m_dav.connection(), fileIds.mid(0, batchSize)))) {
        const auto id = resource.toInt64(dav::prop::fileId);
        if (id)
            result[*id] = InsightsParser::exifTags(resource);
    }
    return result;
}

} // namespace ncp::net
