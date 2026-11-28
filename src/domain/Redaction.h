// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Takes what identifies a person out of a log line before it is written (SPEC §4.5, Apple §4.5): URLs, hosts, e-mail
// addresses, paths, file names of media, tokens, and the account's own strings (user ids, login names, display
// names, hosts). Ported from photos-apple: PhotosCore/Diagnostics.swift (redact).

#pragma once

#include <QString>
#include <QStringList>

namespace ncp::domain::Redaction {

/// The redacted text. `secrets` are replaced by `<account>` (strings under 4 characters only as whole words).
QString redact(const QString &text, const QStringList &secrets = {});

} // namespace ncp::domain::Redaction
