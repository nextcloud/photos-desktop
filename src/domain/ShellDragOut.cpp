// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShellDragOut.h"

#include <QFileInfo>
#include <QtEndian>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain::ShellDragOut {

namespace {

void putLittle32(QByteArray &data, qsizetype at, quint32 value)
{
    qToLittleEndian(value, data.data() + at);
}

} // namespace

QString safeName(const QString &name)
{
    QString result;
    result.reserve(name.size());
    for (const QChar c : name) {
        if (c.unicode() < 0x20 || QStringView(u"\\/:*?\"<>|").contains(c))
            result.append(u'_');
        else
            result.append(c);
    }
    while (result.endsWith(u'.') || result.endsWith(u' '))
        result.chop(1);
    while (result.startsWith(u' '))
        result.remove(0, 1);
    if (result.isEmpty() || result.startsWith(u'.'))
        result.prepend(u"photo"_s);
    // Reserved device names, also with an extension (`CON.jpg`).
    const QString stem = result.section(u'.', 0, 0).toUpper();
    static const QStringList reserved{u"CON"_s, u"PRN"_s, u"AUX"_s, u"NUL"_s, u"COM1"_s, u"COM2"_s, u"COM3"_s, u"COM4"_s,
                                      u"COM5"_s, u"COM6"_s, u"COM7"_s, u"COM8"_s, u"COM9"_s, u"LPT1"_s, u"LPT2"_s, u"LPT3"_s,
                                      u"LPT4"_s, u"LPT5"_s, u"LPT6"_s, u"LPT7"_s, u"LPT8"_s, u"LPT9"_s};
    if (reserved.contains(stem))
        result.prepend(u'_');
    constexpr qsizetype maxLength = 200;
    if (result.size() > maxLength) {
        const qsizetype dot = result.lastIndexOf(u'.');
        const QString extension = dot > 0 && result.size() - dot <= 16 ? result.mid(dot) : QString();
        result = result.left(maxLength - extension.size()) + extension;
    }
    return result;
}

QString uniqueName(const QString &name, const QStringList &taken)
{
    const qsizetype dot = name.lastIndexOf(u'.');
    for (int n = 1;; ++n) {
        QString candidate = name;
        if (n > 1)
            candidate = dot > 0 ? name.left(dot) + u" (%1)"_s.arg(n) + name.mid(dot) : name + u" (%1)"_s.arg(n);
        if (!taken.contains(candidate, Qt::CaseInsensitive))
            return candidate;
    }
}

std::vector<Entry> plan(const std::vector<MediaItem> &items, const std::function<QString(const MediaItem &)> &localCopy)
{
    std::vector<Entry> entries;
    entries.reserve(items.size());
    QStringList taken;
    for (const auto &item : items) {
        Entry entry;
        entry.fileId = item.fileId;
        entry.name = uniqueName(safeName(item.name), taken);
        taken.append(entry.name);
        entry.localSource = localCopy ? localCopy(item) : QString();
        entry.direct = !entry.localSource.isEmpty() && QFileInfo(entry.localSource).fileName() == entry.name;
        entry.remotePath = item.path;
        entry.size = item.size;
        entry.timestamp = item.timestamp();
        entries.push_back(std::move(entry));
    }
    return entries;
}

int downloadsNeeded(const std::vector<Entry> &entries)
{
    int count = 0;
    for (const auto &entry : entries)
        count += entry.localSource.isEmpty();
    return count;
}

quint64 windowsFileTime(double unixSeconds)
{
    constexpr quint64 epochDifference = 11644473600ULL; // seconds from 1601-01-01 to 1970-01-01
    if (unixSeconds <= -double(epochDifference))
        return 0;
    return quint64((unixSeconds + double(epochDifference)) * 10'000'000.0);
}

QByteArray fileGroupDescriptor(const std::vector<Entry> &entries)
{
    QByteArray data(4 + qsizetype(entries.size()) * descriptorSize, '\0');
    putLittle32(data, 0, quint32(entries.size()));
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto &entry = entries[i];
        const qsizetype base = 4 + qsizetype(i) * descriptorSize;
        putLittle32(data, base + descriptorFlagsOffset, descriptorFlags);
        putLittle32(data, base + descriptorAttributesOffset, 0x80); // FILE_ATTRIBUTE_NORMAL
        const quint64 time = windowsFileTime(entry.timestamp);
        putLittle32(data, base + descriptorWriteTimeOffset, quint32(time & 0xffffffffULL));
        putLittle32(data, base + descriptorWriteTimeOffset + 4, quint32(time >> 32));
        const quint64 size = quint64(std::max<qint64>(0, entry.size));
        putLittle32(data, base + descriptorSizeHighOffset, quint32(size >> 32));
        putLittle32(data, base + descriptorSizeLowOffset, quint32(size & 0xffffffffULL));
        const QString name = entry.name.left(descriptorNameChars - 1);
        for (qsizetype c = 0; c < name.size(); ++c)
            qToLittleEndian(quint16(name.at(c).unicode()), data.data() + base + descriptorNameOffset + c * 2);
    }
    return data;
}

} // namespace ncp::domain::ShellDragOut
