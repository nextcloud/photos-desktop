// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Album sharing rules (SPEC §7.6, Apple SH-1/SH-2): applying the user's change of collaborators to the list the server
// has now. Pure; no I/O.
// Ported from photos-apple: PhotosNetworking/Photos/SharingAPI.swift (mergeCollaborators).

#pragma once

#include "model/Model.h"

namespace ncp::domain::Sharing {

/// Collaborators are the same when type and id match; an album has at most one public link, whose id (the token)
/// only the server knows.
QString key(const Collaborator &collaborator);

/// Applies the difference between `base` (what the user started from) and `desired` (what the user wants) to
/// `current` (what the server has now), so a collaborator someone added elsewhere in the meantime is not dropped.
QList<Collaborator> merge(const QList<Collaborator> &base, const QList<Collaborator> &desired,
                          const QList<Collaborator> &current);

/// The public link of an album, if it has one.
std::optional<Collaborator> publicLink(const QList<Collaborator> &collaborators);

} // namespace ncp::domain::Sharing
