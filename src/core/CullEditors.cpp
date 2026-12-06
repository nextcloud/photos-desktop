// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CullEditors.h"

#include "LocalFiles.h"
#include "net/Client.h"
#include "store/Sqlite.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QLoggingCategory>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

Q_LOGGING_CATEGORY(lcCullEditors, "ncp.cull.editors")

using namespace Qt::StringLiterals;

namespace ncp::core {

// MARK: - Discovery

namespace CullEditorDiscovery {

QStringList splitExec(const QString &exec)
{
    QStringList result;
    QString current;
    bool quoted = false, any = false;
    for (qsizetype i = 0; i < exec.size(); ++i) {
        const QChar c = exec[i];
        if (quoted) {
            if (c == u'\\' && i + 1 < exec.size()) {
                current += exec[++i];
            } else if (c == u'"') {
                quoted = false;
            } else {
                current += c;
            }
        } else if (c == u'"') {
            quoted = true;
            any = true;
        } else if (c.isSpace()) {
            if (any || !current.isEmpty())
                result << current;
            current.clear();
            any = false;
        } else {
            current += c;
        }
    }
    if (any || !current.isEmpty())
        result << current;
    QStringList arguments;
    for (auto argument : result) {
        if (argument == u"%f" || argument == u"%F" || argument == u"%u" || argument == u"%U") {
            arguments << u"%f"_s;
            continue;
        }
        // Other field codes (%i, %c, %k, deprecated ones) are dropped; "%%" is a percent sign.
        if (argument.size() == 2 && argument.startsWith(u'%'))
            continue;
        argument.replace(u"%%"_s, u"%"_s);
        arguments << argument;
    }
    return arguments;
}

std::optional<ExternalEditor> fromDesktopEntry(const QString &id, const QString &contents)
{
    QString name, exec;
    bool inEntry = false, hidden = false;
    for (const auto &rawLine : contents.split(u'\n')) {
        const QString line = rawLine.trimmed();
        if (line.startsWith(u'[')) {
            inEntry = line == u"[Desktop Entry]";
            continue;
        }
        if (!inEntry)
            continue;
        const qsizetype equals = line.indexOf(u'=');
        if (equals <= 0)
            continue;
        const QString key = line.left(equals).trimmed();
        const QString value = line.mid(equals + 1).trimmed();
        if (key == u"Name")
            name = value;
        else if (key == u"Exec")
            exec = value;
        else if ((key == u"Hidden" || key == u"NoDisplay") && value == u"true")
            hidden = true;
    }
    if (hidden || exec.isEmpty() || name.isEmpty())
        return std::nullopt;
    auto parts = splitExec(exec);
    if (parts.isEmpty())
        return std::nullopt;
    ExternalEditor editor;
    editor.id = id;
    editor.name = name;
    editor.program = parts.takeFirst();
    editor.arguments = parts;
    return editor;
}

QStringList arguments(const ExternalEditor &editor, const QString &file)
{
    QStringList result;
    bool placed = false;
    for (const auto &argument : editor.arguments) {
        if (argument == u"%f") {
            result << file;
            placed = true;
        } else {
            result << argument;
        }
    }
    if (!placed)
        result << file;
    return result;
}

QString copyName(const QString &name, const QString &extension, int attempt)
{
    const QString suffix = attempt <= 1 ? QCoreApplication::translate("CullEditors", " (edited)")
                                        : QCoreApplication::translate("CullEditors", " (edited %1)").arg(attempt);
    return name + suffix + (extension.isEmpty() ? QString() : u'.' + extension);
}

bool makePrivateFolder(const QString &path)
{
#ifdef Q_OS_UNIX
    const QByteArray native = QFile::encodeName(path);
    // Opened without following a link, so what is checked is what is used.
    int fd = ::open(native.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT) {
        if (::mkdir(native.constData(), 0700) != 0 && errno != EEXIST)
            return false;
        fd = ::open(native.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    }
    if (fd < 0) {
        qCWarning(lcCullEditors) << "not a folder of its own:" << path;
        return false;
    }
    struct stat st{};
    bool ok = ::fstat(fd, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == ::geteuid() &&
              (st.st_mode & (S_IWGRP | S_IWOTH)) == 0;
    // Ours and nobody else could write to it: readable for others only by an older version's umask, closed now.
    if (ok && (st.st_mode & 077) != 0)
        ok = ::fchmod(fd, 0700) == 0;
    ::close(fd);
    if (!ok)
        qCWarning(lcCullEditors) << "refusing a folder of someone else or one others can write to:" << path;
    return ok;
#else
    QFileInfo info(path);
    if (!info.exists() && !QDir().mkdir(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return false;
    info.refresh();
    return info.isDir() && !info.isSymbolicLink() && !info.isJunction();
#endif
}

QString privateRoot()
{
    // Per user: $XDG_RUNTIME_DIR on Linux (Qt makes sure it is the user's own), the user's temporary folder on macOS
    // and Windows; never the shared /tmp.
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    QString base = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (base.isEmpty())
        base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
#else
    const QString base = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
#endif
    if (base.isEmpty() || !QDir().mkpath(base))
        return {};
    const QString root = base + u"/nextcloud-photos-edit"_s;
    return makePrivateFolder(root) ? root : QString();
}

bool isExport(const QString &fileName)
{
    // Photos only: sidecars (darktable's .xmp, RawTherapee's .pp3), project files and videos stay local.
    return !fileName.startsWith(u'.') && LocalFiles::isMedia(fileName) && !LocalFiles::isVideo(fileName);
}

std::vector<ExternalEditor> installed()
{
    std::vector<ExternalEditor> result;
    auto add = [&](const ExternalEditor &editor) {
        if (std::none_of(result.begin(), result.end(), [&](const ExternalEditor &e) { return e.name == editor.name; }))
            result.push_back(editor);
    };
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    // Desktop files (native packages and Flatpak exports), then plain programs on the PATH.
    const QList<std::pair<QStringList, QString>> known{
        {{u"org.gimp.GIMP.desktop"_s, u"gimp.desktop"_s}, u"gimp"_s},
        {{u"org.darktable.darktable.desktop"_s, u"darktable.desktop"_s}, u"darktable"_s},
        {{u"com.rawtherapee.RawTherapee.desktop"_s, u"rawtherapee.desktop"_s}, u"rawtherapee"_s},
        {{u"org.kde.krita.desktop"_s, u"krita.desktop"_s}, u"krita"_s},
    };
    for (const auto &[ids, program] : known) {
        bool found = false;
        for (const auto &id : ids) {
            const QString path = QStandardPaths::locate(QStandardPaths::ApplicationsLocation, id);
            QFile file(path);
            if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
                continue;
            if (const auto editor = fromDesktopEntry(id, QString::fromUtf8(file.readAll()))) {
                add(*editor);
                found = true;
                break;
            }
        }
        if (!found) {
            const QString executable = QStandardPaths::findExecutable(program);
            if (!executable.isEmpty()) {
                QString name = program;
                name[0] = name[0].toUpper();
                if (program == u"gimp")
                    name = u"GIMP"_s;
                else if (program == u"rawtherapee")
                    name = u"RawTherapee"_s;
                add({program, name, executable, {u"%f"_s}});
            }
        }
    }
#elif defined(Q_OS_WIN)
    // App Paths: HKCU first, then HKLM (both views of the registry are read by QSettings' native format).
    const QList<std::pair<QStringList, QString>> known{
        {{u"Photoshop.exe"_s}, u"Adobe Photoshop"_s},
        {{u"Photo.exe"_s, u"Affinity Photo 2.exe"_s, u"Affinity Photo.exe"_s}, u"Affinity Photo"_s},
        {{u"gimp-3.0.exe"_s, u"gimp-2.10.exe"_s, u"gimp.exe"_s}, u"GIMP"_s},
        {{u"darktable.exe"_s}, u"darktable"_s},
        {{u"rawtherapee.exe"_s}, u"RawTherapee"_s},
        {{u"krita.exe"_s}, u"Krita"_s},
    };
    for (const auto &[exes, name] : known) {
        for (const auto &exe : exes) {
            QString path;
            for (const auto *hive : {u"HKEY_CURRENT_USER", u"HKEY_LOCAL_MACHINE"}) {
                QSettings key(QString::fromUtf16(hive) + u"\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\"_s + exe,
                              QSettings::NativeFormat);
                path = key.value(u"Default"_s).toString().remove(u'"');
                if (!path.isEmpty() && QFileInfo::exists(path))
                    break;
                path.clear();
            }
            if (!path.isEmpty()) {
                add({exe.toLower(), name, path, {u"%f"_s}});
                break;
            }
        }
    }
#elif defined(Q_OS_MACOS)
    // The Mac is a development platform for this app: the same editors as app bundles.
    const QStringList folders{u"/Applications"_s, QDir::homePath() + u"/Applications"_s};
    const QList<std::pair<QStringList, QString>> known{
        {{u"Adobe Photoshop*"_s}, u"Adobe Photoshop"_s},
        {{u"Affinity Photo*"_s}, u"Affinity Photo"_s},
        {{u"GIMP*"_s}, u"GIMP"_s},
        {{u"darktable*"_s}, u"darktable"_s},
        {{u"RawTherapee*"_s}, u"RawTherapee"_s},
        {{u"krita*"_s}, u"Krita"_s},
        {{u"Pixelmator Pro*"_s}, u"Pixelmator Pro"_s},
    };
    for (const auto &[patterns, name] : known) {
        for (const auto &folder : folders) {
            QDir dir(folder);
            QStringList filters;
            for (const auto &pattern : patterns)
                filters << pattern + u".app"_s;
            // Photoshop lives in a folder of its own ("Adobe Photoshop 2026/Adobe Photoshop 2026.app").
            QStringList found = dir.entryList(filters, QDir::Dirs);
            if (found.isEmpty()) {
                for (const auto &sub : dir.entryList(patterns, QDir::Dirs)) {
                    const auto inner = QDir(dir.filePath(sub)).entryList(filters, QDir::Dirs);
                    if (!inner.isEmpty()) {
                        found << sub + u'/' + inner.first();
                        break;
                    }
                }
            }
            if (!found.isEmpty()) {
                add({name.toLower().remove(u' '), name, u"/usr/bin/open"_s, {u"-a"_s, dir.filePath(found.first()), u"%f"_s}});
                break;
            }
        }
    }
#endif
    std::sort(result.begin(), result.end(), [](const ExternalEditor &a, const ExternalEditor &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    return result;
}

} // namespace CullEditorDiscovery

// MARK: - Sessions

namespace {

struct Upload
{
    int status = 0;
    QString etag;
    QString path;
    bool asCopy = false;
    QString error;
};

QString etagOf(const net::Response &response)
{
    QString etag = QString::fromLatin1(response.header("oc-etag"));
    if (etag.isEmpty())
        etag = QString::fromLatin1(response.header("etag"));
    return etag;
}

net::Response put(const net::ServerConnection &connection, const QString &file, const QString &serverPath,
                  const QByteArray &conditionHeader, const QString &conditionValue)
{
    QFile body(file);
    if (!body.open(QIODevice::ReadOnly))
        throw net::NetworkError(
            net::NetworkError::Kind::LocalFile,
            QCoreApplication::translate("CullEditors", "The saved file could not be read: %1").arg(body.errorString()));
    net::Request request;
    request.method = "PUT";
    request.url = connection.filesUrl(serverPath);
    request.headers = connection.standardHeaders();
    request.header(conditionHeader, conditionValue.toUtf8());
    request.header("Content-Type", "application/octet-stream");
    request.header("X-OC-MTime", QByteArray::number(QFileInfo(file).lastModified().toSecsSinceEpoch()));
    request.bodyDevice = &body;
    request.timeoutMs = 15 * 60'000;
    return net::DavClient(connection).send(request);
}

} // namespace

CullEditors *CullEditors::of(Session *session)
{
    if (!session)
        return nullptr;
    if (auto *existing = session->findChild<CullEditors *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    return new CullEditors(session);
}

CullEditors::CullEditors(Session *session)
    : QObject(session)
    , m_session(session)
    , m_editors(CullEditorDiscovery::installed())
{
    if (const QString root = CullEditorDiscovery::privateRoot(); !root.isEmpty()) {
        const QString accountRoot = root + u'/' + session->account().folderName();
        // Leftover copies of an earlier run are removed (Apple §15.2); the folder is checked first, so neither it nor
        // a link inside it leads elsewhere.
        if (CullEditorDiscovery::makePrivateFolder(accountRoot) && QDir(accountRoot).removeRecursively() &&
            CullEditorDiscovery::makePrivateFolder(accountRoot))
            m_root = accountRoot;
    }
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &CullEditors::watch);
}

QVariantList CullEditors::editors() const
{
    QVariantList result;
    result << QVariantMap{{u"id"_s, u"system"_s}, {u"name"_s, tr("Default App")}};
    for (const auto &editor : m_editors)
        result << QVariantMap{{u"id"_s, editor.id}, {u"name"_s, editor.name}};
    return result;
}

QVariantList CullEditors::sessions() const
{
    QVariantList result;
    for (const auto &s : m_sessions) {
        result << QVariantMap{{u"fileId"_s, s.fileId},
                              {u"name"_s, s.name},
                              {u"editor"_s, s.editorName},
                              {u"state"_s, s.state},
                              {u"copy"_s, !s.copyPath.isEmpty()}};
    }
    return result;
}

bool CullEditors::saveAsCopy() const
{
    return QSettings().value(u"editors/saveAsCopy"_s, false).toBool();
}

void CullEditors::setSaveAsCopy(bool copy)
{
    QSettings().setValue(u"editors/saveAsCopy"_s, copy);
}

CullEditors::EditSession *CullEditors::find(FileId fileId)
{
    for (auto &s : m_sessions)
        if (s.fileId == fileId)
            return &s;
    return nullptr;
}

QString CullEditors::folderFor(FileId fileId) const
{
    return m_root + u'/' + QString::number(fileId);
}

QString CullEditors::localPath(FileId fileId) const
{
    for (const auto &s : m_sessions)
        if (s.fileId == fileId)
            return s.localPath;
    return {};
}

void CullEditors::edit(FileId fileId, const QString &editorId)
{
    if (!m_session)
        return;
    if (auto *open = find(fileId)) {
        launch(*open, editorId);
        return;
    }
    const auto item = m_session->store().item(fileId);
    if (!item || item->kind != MediaKind::Image) {
        Q_EMIT message(tr("Only photos of your library can be edited in another app."));
        return;
    }
    if (m_root.isEmpty()) {
        Q_EMIT message(tr("Couldn't make a private folder for the copy to edit."));
        return;
    }
    EditSession session;
    session.fileId = fileId;
    session.name = item->name;
    session.serverPath = item->path;
    session.canWrite = item->isOwnStorage() || item->permissions.canWrite();
    session.localPath = folderFor(fileId) + u'/' + item->name;
    session.etag = u'"' + item->etag + u'"';
    session.started = QDateTime::currentDateTime();
    session.state = tr("Downloading…");
    QString editorName = tr("Default App");
    for (const auto &editor : m_editors)
        if (editor.id == editorId)
            editorName = editor.name;
    session.editorName = editorId == u"none" ? QString() : editorName;
    m_sessions.push_back(session);
    Q_EMIT sessionsChanged();
    const auto connection = m_session->connection();
    const QString folder = folderFor(fileId);
    const QString local = session.localPath;
    const QString remote = item->path;
    QtConcurrent::run([connection, folder, local, remote]() -> std::pair<QString, QString> {
        if (!CullEditorDiscovery::makePrivateFolder(folder))
            return {{}, QCoreApplication::translate("CullEditors", "no private folder for the copy")};
        try {
            const auto response = net::DavClient(connection).download(connection.filesUrl(remote), local);
            net::HttpClient::throwIfError(response);
            return {etagOf(response), {}};
        } catch (const net::NetworkError &error) {
            return {{}, error.description()};
        }
    }).then(this, [this, fileId, editorId](const std::pair<QString, QString> &outcome) {
        auto *s = find(fileId);
        if (!s)
            return;
        if (!outcome.second.isEmpty()) {
            Q_EMIT message(tr("Couldn't download “%1”: %2").arg(s->name, outcome.second));
            done(fileId);
            return;
        }
        if (!outcome.first.isEmpty())
            s->etag = outcome.first;
        const QFileInfo info(s->localPath);
        s->seenSize = s->uploadedSize = info.size();
        s->seenTime = s->uploadedTime = info.lastModified();
        s->state = tr("Open in %1").arg(s->editorName.isEmpty() ? tr("another app") : s->editorName);
        launch(*s, editorId);
        m_timer.start();
        Q_EMIT sessionsChanged();
    });
}

void CullEditors::launch(const EditSession &session, const QString &editorId)
{
    if (editorId == u"none")
        return;
    if (editorId == u"system" || editorId.isEmpty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(session.localPath));
        return;
    }
    for (const auto &editor : m_editors) {
        if (editor.id != editorId)
            continue;
        if (!QProcess::startDetached(editor.program, CullEditorDiscovery::arguments(editor, session.localPath)))
            Q_EMIT message(tr("Couldn't start %1.").arg(editor.name));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(session.localPath));
}

void CullEditors::watch()
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    for (auto &s : m_sessions) {
        if (s.uploading || s.seenSize < 0)
            continue;
        const QFileInfo info(s.localPath);
        if (info.exists()) {
            const qint64 size = info.size();
            const QDateTime time = info.lastModified();
            if (size != s.seenSize || time != s.seenTime) {
                s.seenSize = size;
                s.seenTime = time;
                s.changedAtMs = nowMs;
            } else if (s.changedAtMs > 0 && nowMs - s.changedAtMs >= 1000 && (size != s.uploadedSize || time != s.uploadedTime)) {
                // Changed, then the same for a second: a finished save.
                s.changedAtMs = 0;
                upload(s, s.localPath, false);
                continue;
            }
        }
        // Saved in another format beside it ("Export As…" into the same folder): photos only, each new or changed
        // version once (a later export under the same name updates its copy).
        const QFileInfo original(s.localPath);
        for (const auto &other : QDir(original.absolutePath()).entryInfoList(QDir::Files)) {
            const QString name = other.fileName();
            if (name == original.fileName() || !CullEditorDiscovery::isExport(name))
                continue;
            if (other.lastModified() < s.started || nowMs - other.lastModified().toMSecsSinceEpoch() < 1500)
                continue;
            const auto known = s.exports.constFind(name);
            if (known != s.exports.cend() && known->size == other.size() && known->time == other.lastModified())
                continue;
            upload(s, other.absoluteFilePath(), true);
            break;
        }
    }
    if (m_sessions.empty())
        m_timer.stop();
}

void CullEditors::upload(EditSession &s, const QString &file, bool otherFormat)
{
    if (!m_session)
        return;
    s.uploading = true;
    s.state = tr("Uploading…");
    Q_EMIT sessionsChanged();
    const bool copy = saveAsCopy() || !s.canWrite || otherFormat || !s.copyPath.isEmpty();
    const auto connection = m_session->connection();
    const QString serverPath = s.serverPath;
    const QString etag = s.etag;
    const QFileInfo info(file);
    const QString exportName = info.fileName();
    const QString copyPath = otherFormat ? s.exports.value(exportName).path : s.copyPath;
    const QString copyEtag = otherFormat ? s.exports.value(exportName).etag : s.copyEtag;
    const qint64 size = info.size();
    const QDateTime time = info.lastModified();
    const FileId fileId = s.fileId;
    QtConcurrent::run([=]() -> Upload {
        Upload result;
        try {
            if (!copy) {
                // A new version: the same path, only when the server still has the version that was downloaded.
                const auto response = put(connection, file, serverPath, "If-Match", etag);
                result.status = response.status;
                if (response.isSuccess()) {
                    result.etag = etagOf(response);
                    result.path = serverPath;
                    return result;
                }
                if (response.status != 412 && response.status != 403) {
                    net::HttpClient::throwIfError(response);
                    return result;
                }
            }
            result.asCopy = true;
            if (!copyPath.isEmpty()) {
                const auto response = put(connection, file, copyPath, "If-Match", copyEtag);
                net::HttpClient::throwIfError(response);
                result.status = response.status;
                result.etag = etagOf(response);
                result.path = copyPath;
                return result;
            }
            // `<name> (edited).<ext>` beside the photo, never over an existing file.
            const QString folder = serverPath.section(u'/', 0, -2);
            const QString base = QFileInfo(serverPath).completeBaseName();
            const QString extension = otherFormat ? info.suffix() : QFileInfo(serverPath).suffix();
            for (int attempt = 1; attempt <= 50; ++attempt) {
                const QString path = folder + u'/' + CullEditorDiscovery::copyName(base, extension, attempt);
                const auto response = put(connection, file, path, "If-None-Match", u"*"_s);
                if (response.status == 412)
                    continue;
                net::HttpClient::throwIfError(response);
                result.status = response.status;
                result.etag = etagOf(response);
                result.path = path;
                return result;
            }
            result.error = u"no free name"_s;
        } catch (const net::NetworkError &error) {
            result.error = error.description();
        }
        return result;
    }).then(this, [this, fileId, size, time, otherFormat, exportName](const Upload &result) {
        auto *s = find(fileId);
        if (!s)
            return;
        s->uploading = false;
        if (otherFormat) {
            // Tried for this version (again at its next save after a failure).
            auto &exported = s->exports[exportName];
            exported.size = size;
            exported.time = time;
            if (result.error.isEmpty()) {
                exported.path = result.path;
                exported.etag = result.etag;
            }
        }
        if (!result.error.isEmpty()) {
            s->state = tr("Not saved: %1").arg(result.error);
            Q_EMIT message(tr("Couldn't save “%1” to your Nextcloud: %2").arg(s->name, result.error));
            Q_EMIT sessionsChanged();
            return;
        }
        if (!otherFormat) {
            s->uploadedSize = size;
            s->uploadedTime = time;
        }
        s->savedAt = QDateTime::currentDateTime();
        const QString at = QLocale().toString(s->savedAt.time(), QLocale::ShortFormat);
        if (result.asCopy) {
            if (!otherFormat) {
                s->copyPath = result.path;
                s->copyEtag = result.etag;
            }
            s->state = tr("Saved as a copy at %1").arg(at);
            Q_EMIT message(tr("Saved “%1” to your Nextcloud as a copy: %2").arg(s->name, result.path.section(u'/', -1)));
        } else {
            if (!result.etag.isEmpty())
                s->etag = result.etag;
            s->state = tr("Saved at %1").arg(at);
            Q_EMIT message(tr("Saved “%1” to your Nextcloud as a new version.").arg(s->name));
        }
        Q_EMIT sessionsChanged();
        if (m_session)
            m_session->syncNow();
    });
}

void CullEditors::done(FileId fileId)
{
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it->fileId != fileId)
            continue;
        QDir(folderFor(fileId)).removeRecursively();
        m_sessions.erase(it);
        Q_EMIT sessionsChanged();
        break;
    }
    if (m_sessions.empty())
        m_timer.stop();
}

} // namespace ncp::core
