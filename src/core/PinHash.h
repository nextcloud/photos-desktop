// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The app PIN as a salted PBKDF2-HMAC-SHA256 hash (SPEC §10: Argon2id where a library offers it; Qt ships PBKDF2, so the
// desktop app stores "pbkdf2-sha256$<iterations>$<salt>$<hash>" in the keychain and never the PIN itself).

#pragma once

#include <QByteArray>
#include <QString>

namespace ncp::core::PinHash {

/// OWASP's 2023 recommendation for PBKDF2-HMAC-SHA256.
constexpr int defaultIterations = 600'000;

/// A new hash of `pin` with a random 16-byte salt. Slow on purpose: call it off the GUI thread.
QString make(const QString &pin, int iterations = defaultIterations);
/// Whether `pin` matches a stored hash (constant-time comparison).
bool verify(const QString &pin, const QString &stored);
QByteArray derive(const QByteArray &password, const QByteArray &salt, int iterations, int length = 32);

} // namespace ncp::core::PinHash
