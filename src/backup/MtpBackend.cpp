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
#include <QMutex>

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

QString MtpBackend::stagingPath(const QString &root, const QString &deviceId, const QString &path)
{
    QString safeId = deviceId;
    safeId.replace(u':', u'-');
    QString relative = QDir::cleanPath(path);
    while (relative.startsWith(u'/') || relative.startsWith(u"../"))
        relative = relative.mid(relative.indexOf(u'/') + 1);
    return QDir(root).filePath(safeId + u'/' + relative);
}

} // namespace ncp::backup
