// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: the single-instance start (SPEC §4.4) when many launches come at once. Explorer's "Upload to Nextcloud
// Photos" starts the app once per selected file; when the app is not running yet, all of them would find no instance
// and each would become one. A lock file (held by the instance for its lifetime; a dead holder's lock is taken over)
// decides who starts: the others wait until its local server answers and hand their arguments over.
//
// Only the same user's processes take part: on Linux (and the development Mac) the socket and the lock live in the
// user's private runtime folder ($XDG_RUNTIME_DIR, else a 0700 folder of the app under Qt's runtime location), and
// the server allows the user only (QLocalServer::UserAccessOption). On Windows the pipe's name carries the user's SID,
// the pipe allows the user only, and a launch hands over only to a server process of the same user.
//
// The hand-over is one compact JSON object and a newline (`encode`/`decode`): file names may contain newlines (Linux),
// so no file name can be mistaken for another item or a command.

#pragma once

#include <QByteArray>
#include <QLocalSocket>
#include <QLockFile>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

class QLocalServer;

namespace ncp::core::ShellInstance {

struct Start
{
    /// Connected to the running instance: hand the arguments over and quit.
    std::unique_ptr<QLocalSocket> socket;
    /// This process is the instance; keep the lock for the process's lifetime (null when the lock could not be taken
    /// and the wait ran out — the instance starts anyway, as before).
    std::unique_ptr<QLockFile> lock;
    /// A server answered under the name but belongs to another user (Windows): nothing was handed over to it.
    bool foreignServer = false;
    bool isInstance() const { return !socket; }
};

/// The user's private folder for the socket and the lock (Unix); empty on Windows, or when no private folder exists
/// and none could be made.
QString runtimeDirectory();
/// The local server's name for this user and app profile: a socket path in `runtimeDirectory()` on Unix, a pipe name
/// with the user's SID on Windows.
QString serverName(const QString &profile = {});

/// The lock file of an instance's server name: next to the socket for a socket path, else in the temporary folder.
QString lockPath(const QString &serverName);

/// Connects to the running instance, or takes the lock to become it. While another process holds the lock (it is
/// starting), retries the connection for up to `waitMs`.
Start connectOrLock(const QString &serverName, int waitMs = 15000);

/// Starts the instance's server for this user only. False (and logged) when it cannot listen: the app then runs
/// without receiving hand-overs, it never leaves the name to someone else.
bool listen(QLocalServer &server, const QString &serverName);

/// What a launch hands over to the running instance.
struct HandOver
{
    enum class Kind {
        Invalid,
        Show,       ///< bring the window forward and open `items` (files, links)
        Upload,     ///< `--upload`: `items` into `album` / `folder`
        Automation, ///< `--automation`: `command`, answered with one line
    };
    Kind kind = Kind::Invalid;
    QStringList items;
    QString album;
    QString folder;
    QString command;
};

/// One line: compact JSON (which never holds a raw newline) and "\n".
QByteArray encode(const HandOver &message);
/// The first complete line of `buffer` as a hand-over; nullopt while no line is complete. A line that is not JSON or
/// not one of the kinds above gives Kind::Invalid.
std::optional<HandOver> decode(const QByteArray &buffer);
/// The most a hand-over may be (the instance drops a connection that sends more without a line end).
inline constexpr qsizetype maximumHandOver = qsizetype(16) * 1024 * 1024;

} // namespace ncp::core::ShellInstance
