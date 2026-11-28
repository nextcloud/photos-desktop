// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LibraryImportFiles.h"

#include "LocalFiles.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace ncp::backup {

QString LibraryImportFile::extension() const
{
    const QString n = name();
    const qsizetype dot = n.lastIndexOf(u'.');
    return dot > 0 ? n.mid(dot + 1).toLower() : QString();
}

QString LibraryImportFiles::relativePath(const QString &path)
{
    const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
    const qsizetype takeout = parts.indexOf(u"Takeout"_s);
    if (takeout >= 0)
        return parts.mid(takeout + 1).join(u'/');
    return parts.join(u'/');
}

std::optional<MediaKind> LibraryImportFiles::kindOf(const QString &name)
{
    return LocalFiles::kindOf(name);
}

bool LibraryImportFiles::isDocumentExtension(const QString &extension)
{
    static const QSet<QString> documents{u"json"_s, u"csv"_s, u"html"_s, u"htm"_s, u"txt"_s, u"css"_s, u"js"_s,
                                         u"md"_s,   u"xml"_s, u"pdf"_s,  u"vcf"_s, u"ics"_s, u"zip"_s};
    return documents.contains(extension.toLower());
}

std::unique_ptr<LibraryImportFiles> LibraryImportFiles::open(const QStringList &paths, const std::atomic<bool> *cancel,
                                                             QStringList *problems)
{
    auto result = std::unique_ptr<LibraryImportFiles>(new LibraryImportFiles);
    auto addZip = [&](const QString &path) {
        auto reader = std::make_unique<LibraryImportZip>(path);
        if (!reader->isOpen()) {
            if (problems)
                problems->append(QFileInfo(path).fileName() + u": "_s + reader->errorString());
            return;
        }
        const int archive = int(result->m_archives.size());
        const auto &entries = reader->entries();
        for (int i = 0; i < int(entries.size()); ++i) {
            const auto &entry = entries[size_t(i)];
            // ZIPs inside ZIP parts are not unpacked; they are reported as not imported.
            if (entry.isDirectory)
                continue;
            LibraryImportFile file;
            file.path = relativePath(entry.path);
            file.size = entry.size;
            file.archive = archive;
            file.entry = i;
            if (!file.path.isEmpty())
                result->m_files.push_back(file);
        }
        result->m_archives.push_back(std::move(reader));
    };
    for (const QString &picked : paths) {
        if (cancel && cancel->load())
            return result;
        const QFileInfo info(picked);
        if (!info.exists())
            continue;
        if (!info.isDir()) {
            if (info.suffix().compare(u"zip"_s, Qt::CaseInsensitive) == 0) {
                addZip(info.absoluteFilePath());
            } else {
                // A single photo or index file picked on its own.
                LibraryImportFile file;
                file.path = info.fileName();
                file.size = quint64(info.size());
                file.localPath = info.absoluteFilePath();
                result->m_files.push_back(file);
            }
            continue;
        }
        const QDir base(info.absoluteFilePath());
        QDirIterator it(info.absoluteFilePath(), QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        std::vector<std::pair<QString, LibraryImportFile>> found;
        while (it.hasNext()) {
            if (cancel && cancel->load())
                return result;
            const QFileInfo fileInfo = it.nextFileInfo();
            // Hidden files and folders (`.DS_Store`, `__MACOSX` resource forks) are not part of an export.
            const QString relative = base.relativeFilePath(fileInfo.absoluteFilePath());
            if (relative.startsWith(u'.') || relative.contains(u"/."_s) || relative.contains(u"__MACOSX"_s))
                continue;
            if (fileInfo.suffix().compare(u"zip"_s, Qt::CaseInsensitive) == 0) {
                addZip(fileInfo.absoluteFilePath());
                continue;
            }
            LibraryImportFile file;
            file.path = relativePath(info.fileName() + u'/' + relative);
            file.size = quint64(fileInfo.size());
            file.localPath = fileInfo.absoluteFilePath();
            found.push_back({file.path, file});
        }
        std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (auto &[path, file] : found)
            result->m_files.push_back(std::move(file));
    }
    return result;
}

QByteArray LibraryImportFiles::data(const LibraryImportFile &file, quint64 limit, QString *error) const
{
    if (file.archive >= 0) {
        auto &archive = *m_archives[size_t(file.archive)];
        return archive.data(archive.entries()[size_t(file.entry)], limit, error);
    }
    if (file.size > limit) {
        if (error)
            *error = u"too large"_s;
        return {};
    }
    QFile f(file.localPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return {};
    }
    return f.readAll();
}

QString LibraryImportFiles::materialize(const LibraryImportFile &file, const QString &directory, bool *isTemporary,
                                        const std::atomic<bool> *cancel, QString *error) const
{
    if (isTemporary)
        *isTemporary = false;
    if (file.archive < 0)
        return file.localPath;
    // A folder of its own keeps the file's name (the upload uses it).
    const QString folder = QDir(directory).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!QDir().mkpath(folder)) {
        if (error)
            *error = u"cannot create %1"_s.arg(folder);
        return {};
    }
    const QString target = QDir(folder).filePath(file.name());
    auto &archive = *m_archives[size_t(file.archive)];
    if (!archive.extract(archive.entries()[size_t(file.entry)], target, cancel, error)) {
        QDir(folder).removeRecursively();
        return {};
    }
    if (isTemporary)
        *isTemporary = true;
    return target;
}

} // namespace ncp::backup
