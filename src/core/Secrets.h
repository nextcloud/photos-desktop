// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// App passwords in the OS keychain (SPEC §5.1.3, §10) via QtKeychain: Windows Credential Manager, Secret Service /
// KWallet on Linux, the macOS Keychain. Unsigned development builds on macOS keep secrets in a user-only file instead,
// because the Keychain asks again after every rebuild (the Apple app does the same, `DevelopmentSecretStore`).

#pragma once

#include <QString>

#include <optional>

namespace ncp::core {

namespace Secrets {
/// Blocking (runs a local event loop); call from the GUI thread.
bool write(const QString &key, const QString &secret, QString *error = nullptr);
std::optional<QString> read(const QString &key, QString *error = nullptr);
void remove(const QString &key);
/// True when secrets go to a file (development builds).
bool usesDevelopmentStore();
} // namespace Secrets

} // namespace ncp::core
