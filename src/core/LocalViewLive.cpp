// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalViewLive.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QtEndian>

using namespace Qt::StringLiterals;

namespace ncp::core::LocalViewLive {

namespace {

constexpr qint64 stillScanBytes = 512 * 1024;
constexpr qint64 maxMoovBytes = 8 * 1024 * 1024;

bool intersects(const QStringList &a, const QStringList &b)
{
    for (const auto &value : a) {
        if (b.contains(value))
            return true;
    }
    return false;
}

/// Whether the identifiers allow the pair: they match, or one side has none.
bool identifiersMatch(const QString &still, const QString &motion)
{
    const QStringList a = stillIdentifiers(still);
    if (a.isEmpty())
        return true;
    const QStringList b = motionIdentifiers(motion);
    return b.isEmpty() || intersects(a, b);
}

} // namespace

bool canBeStill(const QString &fileName)
{
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    return suffix == u"heic" || suffix == u"heif" || suffix == u"jpg" || suffix == u"jpeg";
}

bool canBeMotion(const QString &fileName)
{
    return QFileInfo(fileName).suffix().compare(u"mov"_s, Qt::CaseInsensitive) == 0;
}

QStringList uuidsIn(const QByteArray &data)
{
    static const QRegularExpression pattern(u"[0-9A-F]{8}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{12}"_s);
    QStringList result;
    // Latin-1 keeps every byte at its position; binary bytes never form the pattern by accident in practice.
    const QString text = QString::fromLatin1(data);
    auto it = pattern.globalMatch(text);
    while (it.hasNext()) {
        const QString uuid = it.next().captured();
        if (!result.contains(uuid))
            result.append(uuid);
    }
    return result;
}

QStringList stillIdentifiers(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return uuidsIn(file.read(stillScanBytes));
}

QStringList motionIdentifiers(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const qint64 size = file.size();
    qint64 offset = 0;
    // ISO BMFF / QuickTime: 32-bit size and type; size 1 → a 64-bit size follows; size 0 → to the end of the file.
    for (int boxes = 0; offset + 8 <= size && boxes < 64; ++boxes) {
        if (!file.seek(offset))
            return {};
        const QByteArray header = file.read(16);
        if (header.size() < 8)
            return {};
        quint64 boxSize = qFromBigEndian<quint32>(header.constData());
        const QByteArray type = header.mid(4, 4);
        qint64 headerSize = 8;
        if (boxSize == 1) {
            if (header.size() < 16)
                return {};
            boxSize = qFromBigEndian<quint64>(header.constData() + 8);
            headerSize = 16;
        } else if (boxSize == 0) {
            boxSize = quint64(size - offset);
        }
        if (boxSize < quint64(headerSize) || boxSize > quint64(size - offset))
            return {};
        if (type == "moov") {
            if (boxSize > quint64(maxMoovBytes))
                return {};
            file.seek(offset + headerSize);
            return uuidsIn(file.read(qint64(boxSize) - headerSize));
        }
        offset += qint64(boxSize);
    }
    return {};
}

QString motionFor(const QString &stillPath)
{
    const QFileInfo still(stillPath);
    if (!canBeStill(still.fileName()))
        return {};
    const QDir folder = still.absoluteDir();
    const QString base = still.completeBaseName();
    for (const auto &name : folder.entryList({base + u".*"_s}, QDir::Files | QDir::Readable | QDir::Hidden)) {
        if (!canBeMotion(name) || QFileInfo(name).completeBaseName().compare(base, Qt::CaseInsensitive) != 0)
            continue;
        const QString motion = folder.filePath(name);
        if (identifiersMatch(still.absoluteFilePath(), motion))
            return motion;
    }
    return {};
}

QStringList withoutMotionHalves(const QStringList &files, const QString &keep)
{
    // Stills by folder and base name (case-insensitive, as file systems on Windows and macOS compare names).
    QHash<QString, QString> stills;
    for (const auto &file : files) {
        if (canBeStill(file)) {
            const QFileInfo info(file);
            stills.insert((info.absolutePath() + u'/' + info.completeBaseName()).toLower(), file);
        }
    }
    QStringList result;
    result.reserve(files.size());
    for (const auto &file : files) {
        if (file != keep && canBeMotion(file)) {
            const QFileInfo info(file);
            const QString still = stills.value((info.absolutePath() + u'/' + info.completeBaseName()).toLower());
            if (!still.isEmpty() && identifiersMatch(still, file))
                continue;
        }
        result.append(file);
    }
    return result;
}

} // namespace ncp::core::LocalViewLive
