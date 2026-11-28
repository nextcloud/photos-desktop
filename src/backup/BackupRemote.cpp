// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BackupRemote.h"

#include <QJsonArray>
#include <QJsonObject>

#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace p = dav::prop;

BackupRemote::BackupRemote(net::ServerConnection connection, ServerFeatures features, net::CancelTokenPtr cancel)
    : m_api(std::move(connection), std::move(cancel))
    , m_features(std::move(features))
{
}

dav::Search BackupRemote::candidateSearch(const net::ServerConnection &connection, const QStringList &mimeTypes, double start,
                                          double end)
{
    using dav::Condition;
    dav::Search search;
    search.select = {p::fileId, p::contentType, p::size, p::lastModified, p::metadataOriginalDateTime, p::metadataSize};
    search.scopes = {dav::Search::Scope{connection.filesHref(u"/"_s)}};
    search.condition = Condition::all({
        net::PhotosApi::mimeCondition(mimeTypes),
        Condition::any({
            Condition::all({Condition::gte(p::metadataOriginalDateTime, dav::number(std::floor(start) - 14 * 3600)),
                            Condition::lte(p::metadataOriginalDateTime, dav::number(std::ceil(end) + 14 * 3600))}),
            Condition::all({Condition::gte(p::lastModified, dav::isoDate(std::floor(start))),
                            Condition::lte(p::lastModified, dav::isoDate(std::ceil(end)))}),
        }),
    });
    search.limit = candidateLimit;
    return search;
}

std::vector<RemoteCandidate> BackupRemote::candidates(double start, double end) const
{
    QStringList mimes = m_features.allMimeTypes();
    for (const auto &extra : MimeTypes::extras()) {
        if (!mimes.contains(extra))
            mimes.append(extra);
    }
    const auto resources = m_api.dav().search(candidateSearch(connection(), mimes, start, end), 300'000);
    std::vector<RemoteCandidate> result;
    result.reserve(resources.size());
    for (const auto &resource : resources) {
        const auto item = net::MediaParser::mediaItem(resource, connection());
        if (!item)
            continue;
        result.push_back({item->fileId, item->path, item->kind, item->size, item->capturedAt, item->modifiedAt, item->width,
                          item->height});
    }
    return result;
}

QHash<QString, RemoteCandidate> BackupRemote::lookupHashes(const QStringList &sha256) const
{
    QHash<QString, RemoteCandidate> result;
    if (!hasHashLookup())
        return result;
    for (qsizetype from = 0; from < sha256.size(); from += hashBatch) {
        QList<std::pair<QString, QString>> form;
        for (const auto &hash : sha256.mid(from, hashBatch))
            form.append({u"sha256[]"_s, hash});
        const QJsonObject found = m_api.ocs().request("POST", u"ocs/v2.php/apps/photos/api/v1/hashes/lookup"_s, {}, form)
                                      .toObject()
                                      .value(u"found"_s)
                                      .toObject();
        for (auto it = found.begin(); it != found.end(); ++it) {
            const auto files = it.value().toArray();
            if (files.isEmpty())
                continue;
            const auto first = files.first().toObject();
            RemoteCandidate candidate;
            candidate.fileId = first.value(u"fileId"_s).toInteger();
            candidate.path = first.value(u"path"_s).toString();
            result.insert(it.key().toLower(), candidate);
        }
    }
    return result;
}

} // namespace ncp::backup
