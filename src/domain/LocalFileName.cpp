// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LocalFileName.h"

#include <QDir>
#include <QFileInfo>
#include <QStringList>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain::LocalFileName {

QString sanitized(const QString &serverName, qint64 fileId)
{
    // The last segment only: "a/b\c.jpg" → "c.jpg", "C:evil.jpg" → "evil.jpg".
    QString name = serverName;
    const qsizetype slash = std::max(name.lastIndexOf(u'/'), name.lastIndexOf(u'\\'));
    if (slash >= 0)
        name = name.mid(slash + 1);
    if (name.size() >= 2 && name.at(1) == u':' && name.at(0).isLetter())
        name = name.mid(2);

    QString result;
    result.reserve(name.size());
    for (const QChar c : name) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f || QStringView(u"\\/:*?\"<>|").contains(c))
            result.append(u'_');
        else
            result.append(c);
    }
    while (result.endsWith(u'.') || result.endsWith(u' '))
        result.chop(1);
    while (result.startsWith(u' '))
        result.remove(0, 1);
    if (result.isEmpty())
        return u"photo-%1"_s.arg(fileId);
    // Reserved device names, also with an extension (`CON.jpg`, `com1.txt`).
    static const QStringList reserved{u"CON"_s,  u"PRN"_s,  u"AUX"_s,  u"NUL"_s,  u"COM1"_s, u"COM2"_s,
                                      u"COM3"_s, u"COM4"_s, u"COM5"_s, u"COM6"_s, u"COM7"_s, u"COM8"_s,
                                      u"COM9"_s, u"LPT1"_s, u"LPT2"_s, u"LPT3"_s, u"LPT4"_s, u"LPT5"_s,
                                      u"LPT6"_s, u"LPT7"_s, u"LPT8"_s, u"LPT9"_s};
    if (reserved.contains(result.section(u'.', 0, 0).trimmed().toUpper()))
        result.prepend(u'_');
    constexpr qsizetype maxLength = 200;
    if (result.size() > maxLength) {
        const qsizetype dot = result.lastIndexOf(u'.');
        const QString extension = dot > 0 && result.size() - dot <= 16 ? result.mid(dot) : QString();
        result = result.left(maxLength - extension.size()) + extension;
    }
    return result;
}

bool isInside(const QString &folder, const QString &path)
{
    QString base = QDir::cleanPath(QDir(folder).absolutePath());
    const QString target = QDir::cleanPath(QDir(folder).absoluteFilePath(path));
    if (target == base)
        return true;
    if (!base.endsWith(u'/'))
        base += u'/';
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    constexpr auto sensitivity = Qt::CaseInsensitive;
#else
    constexpr auto sensitivity = Qt::CaseSensitive;
#endif
    return target.startsWith(base, sensitivity);
}

QString uniquePath(const QString &folder, const QString &name)
{
    const QDir dir(folder);
    QString target = dir.filePath(name);
    const qsizetype dot = name.lastIndexOf(u'.');
    const QString stem = dot > 0 ? name.left(dot) : name;
    const QString extension = dot > 0 ? name.mid(dot) : QString();
    for (int n = 2; QFileInfo::exists(target); ++n)
        target = dir.filePath(stem + u" (%1)"_s.arg(n) + extension);
    return target;
}

} // namespace ncp::domain::LocalFileName
