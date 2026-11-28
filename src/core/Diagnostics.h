// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Logging and diagnostics (SPEC §4.5, Apple §4.5): a Qt message handler writes every message, redacted, into a
// rotating log in the app data folder (`diagnostics.log`, `.1`, `.2`; 256 KB each); "Keep log across restarts" (on by
// default) keeps the files of earlier runs; the organisation's `disable_log` policy turns all of it off. "Export
// Diagnostics…" writes one text bundle with versions, the server features and the log.
// Ported from photos-apple: PhotosCore/DiagnosticsLog.swift, Diagnostics.swift.

#pragma once

#include <QMutex>
#include <QString>
#include <QStringList>

namespace ncp::core {

/// Log files that never take more than `maxBytes × (rotations + 1)`.
class RotatingLog
{
public:
    explicit RotatingLog(QString directory, qint64 maxBytes = 256 * 1024, int rotations = 2);
    void append(const QString &line);
    /// The files, oldest first (existing ones only).
    QStringList files() const;
    QString readAll() const;
    void removeAll();
    QString directory() const { return m_directory; }

private:
    QString current() const;
    QString rotated(int index) const;
    void rotate();
    QString m_directory;
    qint64 m_maxBytes;
    int m_rotations;
    mutable QMutex m_mutex;
};

namespace Diagnostics {
/// Installs the message handler and opens the log in `directory` (unless `disabled` by policy).
void install(const QString &directory, bool disabled);
bool isDisabled();
/// The accounts' strings taken out of every line (user ids, login names, display names, hosts).
void setSecrets(const QStringList &secrets);
QStringList secrets();
bool keepAcrossRestarts();
void setKeepAcrossRestarts(bool keep);
/// The kept log, oldest first (already redacted when written).
QString logText();
/// One line as written: time, level, category, redacted message.
QString formatLine(const QString &time, const QString &level, const QString &category, const QString &message,
                   const QStringList &secrets);
} // namespace Diagnostics

} // namespace ncp::core
