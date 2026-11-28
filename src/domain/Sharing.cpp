// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosNetworking/Photos/SharingAPI.swift.

#include "Sharing.h"

#include <QSet>

using namespace Qt::StringLiterals;

namespace ncp::domain::Sharing {

QString key(const Collaborator &collaborator)
{
    if (collaborator.type == Collaborator::Kind::PublicLink)
        return u"link"_s;
    return QString::number(int(collaborator.type)) + u':' + collaborator.id;
}

QList<Collaborator> merge(const QList<Collaborator> &base, const QList<Collaborator> &desired,
                          const QList<Collaborator> &current)
{
    QSet<QString> baseKeys, desiredKeys, currentKeys;
    for (const auto &c : base)
        baseKeys.insert(key(c));
    for (const auto &c : desired)
        desiredKeys.insert(key(c));
    for (const auto &c : current)
        currentKeys.insert(key(c));
    const QSet<QString> removed = baseKeys - desiredKeys;
    QList<Collaborator> merged;
    for (const auto &c : current) {
        if (!removed.contains(key(c)))
            merged.append(c);
    }
    for (const auto &c : desired) {
        const QString k = key(c);
        if (!baseKeys.contains(k) && !currentKeys.contains(k)) {
            merged.append(c);
            currentKeys.insert(k);
        }
    }
    return merged;
}

std::optional<Collaborator> publicLink(const QList<Collaborator> &collaborators)
{
    for (const auto &c : collaborators) {
        if (c.type == Collaborator::Kind::PublicLink)
            return c;
    }
    return std::nullopt;
}

} // namespace ncp::domain::Sharing
