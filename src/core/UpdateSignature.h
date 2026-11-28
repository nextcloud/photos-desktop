// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ed25519 signature check for the update feed (SPEC §8.10): the feed is signed with Nextcloud's release key, the app
// carries the public key (`NCP_UPDATE_PUBLIC_KEY` at configure time). Verification only; Qt has no Ed25519.

#pragma once

#include <QByteArray>

namespace ncp::core::updates {

/// True when `signature` (64 bytes) is a valid Ed25519 signature of `message` by `publicKey` (32 bytes).
bool verifyEd25519(const QByteArray &message, const QByteArray &signature, const QByteArray &publicKey);

} // namespace ncp::core::updates
