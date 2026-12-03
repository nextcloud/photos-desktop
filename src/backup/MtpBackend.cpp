// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MtpBackend.h"

#if defined(NCP_HAVE_GPHOTO2)
#include "MtpGphoto.h"
#elif defined(Q_OS_WIN)
#include "MtpWpd.h"
#endif

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace {
MtpBackend *s_override = nullptr;
QMutex s_knownMutex;
std::vector<MtpDevice> s_known; // guarded by s_knownMutex
} // namespace

void MtpBackend::remember(const std::vector<MtpDevice> &devices)
{
    QMutexLocker lock(&s_knownMutex);
    s_known = devices;
}

std::optional<MtpDevice> MtpBackend::known(const QString &deviceId)
{
    QMutexLocker lock(&s_knownMutex);
    for (const auto &device : s_known) {
        if (device.id == deviceId)
            return device;
    }
    return std::nullopt;
}

MtpBackend *MtpBackend::instance()
{
    if (s_override)
        return s_override;
#if defined(NCP_HAVE_GPHOTO2)
    static MtpGphoto backend;
    return &backend;
#elif defined(Q_OS_WIN)
    static MtpWpd backend;
    return &backend;
#else
    return nullptr;
#endif
}

void MtpBackend::setInstance(MtpBackend *backend)
{
    s_override = backend;
}

QString MtpBackend::deviceId(const QString &model, const QString &serialOrPort)
{
    const QByteArray key = model.toUtf8() + '\n' + serialOrPort.toUtf8();
    return u"device:mtp-"_s + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(16));
}

QString MtpBackend::safeName(const QString &name)
{
    static const QString forbidden = u"/\\:*?\"<>|"_s;
    QString safe = name;
    for (QChar &c : safe) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f || forbidden.contains(c))
            c = u'_';
    }
    // Windows drops trailing dots and spaces ("IMG." is "IMG", ".." is the parent): never keep one.
    for (qsizetype i = safe.size() - 1; i >= 0 && (safe.at(i) == u'.' || safe.at(i) == u' '); --i)
        safe[i] = u'_';
    if (safe.isEmpty())
        return u"_"_s;
    static const QRegularExpression reserved(u"^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\\..*)?$"_s,
                                             QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(safe).hasMatch())
        safe.prepend(u'_');
    return safe;
}

QString MtpBackend::safeRelativePath(const QString &devicePath)
{
    QStringList parts;
    for (const auto &segment : devicePath.split(u'/', Qt::SkipEmptyParts))
        parts.append(safeName(segment));
    return parts.join(u'/');
}

QString MtpBackend::stagingPath(const QString &root, const QString &deviceId, const QString &path)
{
    const QString relative = safeRelativePath(path);
    const QString folder = QDir(root).filePath(safeName(deviceId));
    return relative.isEmpty() ? folder : QDir(folder).filePath(relative);
}

bool MtpBackend::isInside(const QString &root, const QString &path)
{
    const QString cleanRoot = QDir::cleanPath(QDir(root).absolutePath());
    const QString cleanPath = QDir::cleanPath(QDir(cleanRoot).absoluteFilePath(path));
    const Qt::CaseSensitivity cs =
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    if (!cleanPath.startsWith(cleanRoot + u'/', cs))
        return false;
    const QString canonicalRoot = QFileInfo(cleanRoot).canonicalFilePath();
    if (canonicalRoot.isEmpty())
        return false;
    // The part that exists, with its links resolved, must still be below the root.
    QString existing = cleanPath;
    while (existing.size() > cleanRoot.size() && !QFileInfo(existing).exists() && !QFileInfo(existing).isSymLink())
        existing = QFileInfo(existing).absolutePath();
    if (existing.size() <= cleanRoot.size())
        return true; // nothing below the root exists yet
    const QString canonical = QFileInfo(existing).canonicalFilePath();
    return !canonical.isEmpty() && canonical.startsWith(canonicalRoot + u'/', cs);
}

} // namespace ncp::backup
