// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LibraryImportZip.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#ifdef NCP_HAVE_MINIZIP
#if __has_include(<minizip/unzip.h>)
#include <minizip/unzip.h>
#include <minizip/zip.h>
#else
#include <unzip.h>
#include <zip.h>
#endif
#endif

using namespace Qt::StringLiterals;

namespace ncp::backup {

#ifdef NCP_HAVE_MINIZIP

namespace {

// File access through QFile, so paths with any characters work on every platform.
voidpf ZCALLBACK qtOpen(voidpf, const void *filename, int mode)
{
    if (!filename)
        return nullptr;
    auto *file = new QFile(*static_cast<const QString *>(filename));
    QIODevice::OpenMode flags;
    if ((mode & ZLIB_FILEFUNC_MODE_READWRITEFILTER) == ZLIB_FILEFUNC_MODE_READ)
        flags = QIODevice::ReadOnly;
    else if (mode & ZLIB_FILEFUNC_MODE_CREATE)
        flags = QIODevice::WriteOnly | QIODevice::Truncate;
    else
        flags = QIODevice::ReadWrite;
    if (!file->open(flags)) {
        delete file;
        return nullptr;
    }
    return file;
}

uLong ZCALLBACK qtRead(voidpf, voidpf stream, void *buffer, uLong size)
{
    const qint64 read = static_cast<QFile *>(stream)->read(static_cast<char *>(buffer), qint64(size));
    return read < 0 ? 0 : uLong(read);
}

uLong ZCALLBACK qtWrite(voidpf, voidpf stream, const void *buffer, uLong size)
{
    const qint64 written = static_cast<QFile *>(stream)->write(static_cast<const char *>(buffer), qint64(size));
    return written < 0 ? 0 : uLong(written);
}

ZPOS64_T ZCALLBACK qtTell(voidpf, voidpf stream)
{
    return ZPOS64_T(static_cast<QFile *>(stream)->pos());
}

long ZCALLBACK qtSeek(voidpf, voidpf stream, ZPOS64_T offset, int origin)
{
    auto *file = static_cast<QFile *>(stream);
    qint64 position = qint64(offset);
    if (origin == ZLIB_FILEFUNC_SEEK_CUR)
        position += file->pos();
    else if (origin == ZLIB_FILEFUNC_SEEK_END)
        position += file->size();
    return file->seek(position) ? 0 : -1;
}

int ZCALLBACK qtClose(voidpf, voidpf stream)
{
    auto *file = static_cast<QFile *>(stream);
    file->close();
    delete file;
    return 0;
}

int ZCALLBACK qtError(voidpf, voidpf stream)
{
    return static_cast<QFile *>(stream)->error() == QFileDevice::NoError ? 0 : -1;
}

zlib_filefunc64_def qtFunctions()
{
    zlib_filefunc64_def functions{};
    functions.zopen64_file = qtOpen;
    functions.zread_file = qtRead;
    functions.zwrite_file = qtWrite;
    functions.ztell64_file = qtTell;
    functions.zseek64_file = qtSeek;
    functions.zclose_file = qtClose;
    functions.zerror_file = qtError;
    functions.opaque = nullptr;
    return functions;
}

QString entryName(const QByteArray &raw, uLong flags)
{
    // Bit 11: the name is UTF-8. Many tools write UTF-8 without saying so; anything else is read as Latin-1.
    if (flags & (1u << 11))
        return QString::fromUtf8(raw);
    const QString utf8 = QString::fromUtf8(raw);
    return utf8.contains(QChar::ReplacementCharacter) ? QString::fromLatin1(raw) : utf8;
}

} // namespace

bool LibraryImportZip::available()
{
    return true;
}

LibraryImportZip::LibraryImportZip(const QString &path)
    : m_path(path)
{
    auto functions = qtFunctions();
    m_zip = unzOpen2_64(&m_path, &functions);
    if (!m_zip) {
        m_error = QFileInfo::exists(path) ? u"not a ZIP file or damaged"_s : u"file not found"_s;
        return;
    }
    unzFile zip = static_cast<unzFile>(m_zip);
    int status = unzGoToFirstFile(zip);
    while (status == UNZ_OK) {
        unz_file_info64 info{};
        QByteArray name(4096, '\0');
        if (unzGetCurrentFileInfo64(zip, &info, name.data(), uLong(name.size()), nullptr, 0, nullptr, 0) != UNZ_OK) {
            m_error = u"damaged directory"_s;
            break;
        }
        name.truncate(qsizetype(info.size_filename));
        unz64_file_pos position{};
        unzGetFilePos64(zip, &position);
        Entry entry;
        entry.path = entryName(name, info.flag);
        entry.path.replace(u'\\', u'/');
        entry.size = info.uncompressed_size;
        entry.isDirectory = entry.path.endsWith(u'/');
        entry.directoryPosition = position.pos_in_zip_directory;
        entry.number = position.num_of_file;
        // No absolute paths or ways up out of the export.
        while (entry.path.startsWith(u'/'))
            entry.path.remove(0, 1);
        if (!entry.path.split(u'/').contains(u".."_s))
            m_entries.push_back(entry);
        status = unzGoToNextFile(zip);
    }
}

LibraryImportZip::~LibraryImportZip()
{
    if (m_zip)
        unzClose(static_cast<unzFile>(m_zip));
}

bool LibraryImportZip::open(const Entry &entry, QString *error)
{
    unzFile zip = static_cast<unzFile>(m_zip);
    unz64_file_pos position{entry.directoryPosition, entry.number};
    if (!zip || unzGoToFilePos64(zip, &position) != UNZ_OK || unzOpenCurrentFile(zip) != UNZ_OK) {
        if (error)
            *error = u"cannot read %1 in %2"_s.arg(entry.path, QFileInfo(m_path).fileName());
        return false;
    }
    return true;
}

QByteArray LibraryImportZip::data(const Entry &entry, quint64 limit, QString *error)
{
    if (entry.size > limit) {
        if (error)
            *error = u"too large"_s;
        return {};
    }
    QMutexLocker lock(&m_mutex);
    if (!open(entry, error))
        return {};
    unzFile zip = static_cast<unzFile>(m_zip);
    QByteArray result;
    result.reserve(qsizetype(entry.size));
    char buffer[64 * 1024];
    int read = 0;
    while ((read = unzReadCurrentFile(zip, buffer, sizeof buffer)) > 0) {
        result.append(buffer, read);
        if (quint64(result.size()) > limit)
            break;
    }
    const int closed = unzCloseCurrentFile(zip);
    if (read < 0 || closed == UNZ_CRCERROR || quint64(result.size()) > limit) {
        if (error)
            *error = u"damaged entry %1"_s.arg(entry.path);
        return {};
    }
    return result;
}

bool LibraryImportZip::extract(const Entry &entry, const QString &target, const std::atomic<bool> *cancel, QString *error)
{
    QMutexLocker lock(&m_mutex);
    if (!open(entry, error))
        return false;
    unzFile zip = static_cast<unzFile>(m_zip);
    QFile out(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        unzCloseCurrentFile(zip);
        if (error)
            *error = out.errorString();
        return false;
    }
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    int read = 0;
    bool ok = true;
    while ((read = unzReadCurrentFile(zip, buffer.data(), unsigned(buffer.size()))) > 0) {
        if (out.write(buffer.constData(), read) != read) {
            ok = false;
            if (error)
                *error = out.errorString();
            break;
        }
        if (cancel && cancel->load()) {
            ok = false;
            if (error)
                *error = u"cancelled"_s;
            break;
        }
    }
    const int closed = unzCloseCurrentFile(zip);
    out.close();
    if (ok && (read < 0 || closed == UNZ_CRCERROR)) {
        ok = false;
        if (error)
            *error = u"damaged entry %1"_s.arg(entry.path);
    }
    if (!ok)
        QFile::remove(target);
    return ok;
}

bool LibraryImportZip::write(const QString &path, const QList<std::pair<QString, QByteArray>> &files)
{
    auto functions = qtFunctions();
    QString target = path;
    zipFile zip = zipOpen2_64(&target, APPEND_STATUS_CREATE, nullptr, &functions);
    if (!zip)
        return false;
    bool ok = true;
    for (const auto &[name, content] : files) {
        zip_fileinfo info{};
        const QByteArray encoded = name.toUtf8();
        // Bit 11: UTF-8 names.
        if (zipOpenNewFileInZip4_64(zip, encoded.constData(), &info, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED, Z_DEFAULT_COMPRESSION,
                                    0, -MAX_WBITS, DEF_MEM_LEVEL, Z_DEFAULT_STRATEGY, nullptr, 0, 0, 1u << 11, 1) != ZIP_OK) {
            ok = false;
            break;
        }
        if (!content.isEmpty() && zipWriteInFileInZip(zip, content.constData(), unsigned(content.size())) != ZIP_OK)
            ok = false;
        zipCloseFileInZip(zip);
    }
    zipClose(zip, nullptr);
    return ok;
}

#else // no minizip

bool LibraryImportZip::available()
{
    return false;
}

LibraryImportZip::LibraryImportZip(const QString &path)
    : m_path(path)
    , m_error(u"this build cannot read ZIP files (minizip missing)"_s)
{
}

LibraryImportZip::~LibraryImportZip() = default;

bool LibraryImportZip::open(const Entry &, QString *error)
{
    if (error)
        *error = m_error;
    return false;
}

QByteArray LibraryImportZip::data(const Entry &entry, quint64, QString *error)
{
    open(entry, error);
    return {};
}

bool LibraryImportZip::extract(const Entry &entry, const QString &, const std::atomic<bool> *, QString *error)
{
    return open(entry, error);
}

bool LibraryImportZip::write(const QString &, const QList<std::pair<QString, QByteArray>> &)
{
    return false;
}

#endif

} // namespace ncp::backup
