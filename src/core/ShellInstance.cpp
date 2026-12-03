// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShellInstance.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QThread>

#ifdef Q_OS_WIN
#include <windows.h>
// After windows.h, in a block of its own so that sorting the includes keeps it there.
#include <sddl.h>
#else
#include <unistd.h>
#endif

Q_LOGGING_CATEGORY(lcShellInstance, "ncp.instance")

using namespace Qt::StringLiterals;

namespace ncp::core::ShellInstance {

namespace {

#ifdef Q_OS_WIN
/// The SID of the user `process` runs as ("S-1-5-21-…"); empty when it cannot be read.
QString processUserSid(HANDLE process)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token))
        return {};
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    QByteArray buffer(qsizetype(size), Qt::Uninitialized);
    QString result;
    if (size > 0 && GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
        const auto *user = reinterpret_cast<const TOKEN_USER *>(buffer.constData());
        LPWSTR text = nullptr;
        if (ConvertSidToStringSidW(user->User.Sid, &text)) {
            result = QString::fromWCharArray(text);
            LocalFree(text);
        }
    }
    CloseHandle(token);
    return result;
}

/// Whether the pipe's server process runs as this process's user (a pipe name is no secret: anyone could create it
/// first).
bool serverIsOurs(const QLocalSocket &socket)
{
    ULONG pid = 0;
    if (!GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket.socketDescriptor()), &pid))
        return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return false;
    const QString server = processUserSid(process);
    CloseHandle(process);
    const QString own = processUserSid(GetCurrentProcess());
    return !own.isEmpty() && server == own;
}
#else
/// A folder only this user can enter (owner, no group or other permissions).
bool privateDirectory(const QString &path)
{
    if (path.isEmpty())
        return false;
    const QFileInfo info(path);
    if (!info.isDir() || info.ownerId() != uint(geteuid()))
        return false;
    constexpr auto others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                            QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
    return !(info.permissions() & others);
}

bool serverIsOurs(const QLocalSocket &)
{
    return true; // the socket is in a folder only this user can enter
}
#endif

QString kindName(HandOver::Kind kind)
{
    switch (kind) {
    case HandOver::Kind::Show:
        return u"show"_s;
    case HandOver::Kind::Upload:
        return u"upload"_s;
    case HandOver::Kind::Automation:
        return u"automation"_s;
    case HandOver::Kind::Invalid:
        break;
    }
    return u"invalid"_s;
}

} // namespace

QString runtimeDirectory()
{
#ifdef Q_OS_WIN
    return {};
#else
    const QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (privateDirectory(xdg))
        return QDir(xdg).absolutePath();
    // No (usable) $XDG_RUNTIME_DIR: a folder of the app's own below Qt's runtime location, private to the user. The
    // development Mac first tries its per-user $TMPDIR: socket paths are limited to 104 bytes there, and the runtime
    // location (~/Library/Application Support) is long.
    QStringList bases;
#ifdef Q_OS_MACOS
    bases << QDir::tempPath();
#endif
    bases << QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    for (const QString &base : std::as_const(bases)) {
        if (base.isEmpty())
            continue;
        const QString dir = base + u"/nextcloud-photos"_s;
        QDir().mkpath(dir);
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        if (privateDirectory(dir))
            return QDir(dir).absolutePath();
        qCWarning(lcShellInstance) << "not a private folder for the single-instance socket:" << dir;
    }
    return {};
#endif
}

QString serverName(const QString &profile)
{
    const QString suffix = profile.isEmpty() ? QString() : u'-' + profile;
#ifdef Q_OS_WIN
    QString user = processUserSid(GetCurrentProcess());
    if (user.isEmpty())
        user = qEnvironmentVariable("USERNAME");
    return u"com.nextcloud.photos-"_s + user + suffix;
#else
    const QString dir = runtimeDirectory();
    if (dir.isEmpty())
        return {};
    return dir + u"/nextcloud-photos"_s + suffix + u".sock"_s; // short: socket paths are limited to 104–108 bytes
#endif
}

QString lockPath(const QString &serverName)
{
    // A socket path: the lock sits next to it, in the same private folder.
    if (serverName.startsWith(u'/'))
        return serverName + u".lock"_s;
    QString name = serverName;
    name.replace(u'/', u'_').replace(u'\\', u'_');
    return QDir(QDir::tempPath()).filePath(name + u".lock"_s);
}

Start connectOrLock(const QString &serverName, int waitMs)
{
    Start start;
    if (serverName.isEmpty())
        return start; // no private place for a socket: this process runs on its own
    QElapsedTimer elapsed;
    elapsed.start();
    auto lock = std::make_unique<QLockFile>(lockPath(serverName));
    // Only a holder that is no longer running makes the lock stale, never its age (the instance runs for days).
    lock->setStaleLockTime(0);
    for (int attempt = 0;; ++attempt) {
        auto socket = std::make_unique<QLocalSocket>();
        socket->connectToServer(serverName);
        if (socket->waitForConnected(attempt == 0 ? 300 : 1000)) {
            if (serverIsOurs(*socket)) {
                start.socket = std::move(socket);
                return start;
            }
            // Never hand files, links or commands to another user's server.
            if (!start.foreignServer)
                qCWarning(lcShellInstance)
                    << "the single-instance server" << serverName << "belongs to another user; ignoring it";
            start.foreignServer = true;
            socket->abort();
        }
        if (lock->tryLock(0)) {
            start.lock = std::move(lock);
            return start;
        }
        if (elapsed.elapsed() > waitMs)
            return start; // a holder that never answers: start anyway, as before the lock existed
        QThread::msleep(150);
    }
}

bool listen(QLocalServer &server, const QString &serverName)
{
    if (serverName.isEmpty()) {
        qCWarning(lcShellInstance) << "no single-instance server: other launches start their own window";
        return false;
    }
    // A socket file left by a crashed instance (Unix; in the user's own folder, so it is ours).
    QLocalServer::removeServer(serverName);
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(serverName)) {
        qCWarning(lcShellInstance) << "cannot listen as the single instance on" << serverName << ":"
                                   << server.errorString() << "- other launches start their own window";
        return false;
    }
    return true;
}

QByteArray encode(const HandOver &message)
{
    QJsonObject object{{u"command"_s, kindName(message.kind)}};
    switch (message.kind) {
    case HandOver::Kind::Upload:
        object.insert(u"album"_s, message.album);
        object.insert(u"folder"_s, message.folder);
        object.insert(u"items"_s, QJsonArray::fromStringList(message.items));
        break;
    case HandOver::Kind::Show:
        object.insert(u"items"_s, QJsonArray::fromStringList(message.items));
        break;
    case HandOver::Kind::Automation:
        object.insert(u"text"_s, message.command);
        break;
    case HandOver::Kind::Invalid:
        break;
    }
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}

std::optional<HandOver> decode(const QByteArray &buffer)
{
    const qsizetype end = buffer.indexOf('\n');
    if (end < 0)
        return std::nullopt;
    HandOver message;
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(buffer.left(end), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return message;
    const QJsonObject object = document.object();
    const QString command = object.value(u"command"_s).toString();
    QStringList items;
    for (const auto &item : object.value(u"items"_s).toArray()) {
        if (!item.isString())
            return message;
        items.append(item.toString());
    }
    if (command == u"show") {
        message.kind = HandOver::Kind::Show;
        message.items = items;
    } else if (command == u"upload") {
        message.kind = HandOver::Kind::Upload;
        message.items = items;
        message.album = object.value(u"album"_s).toString();
        message.folder = object.value(u"folder"_s).toString();
    } else if (command == u"automation" && object.value(u"text"_s).isString()) {
        message.kind = HandOver::Kind::Automation;
        message.command = object.value(u"text"_s).toString();
    }
    return message;
}

} // namespace ncp::core::ShellInstance
