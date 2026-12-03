// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// MTP/PTP through Windows Portable Devices (SPEC §7.18, Windows): phones and cameras as WPD devices, their objects
// walked from the device object, files read through the default resource stream, thumbnails through the thumbnail
// resource. COM is initialised per call (worker threads). Unverified: built by CI only, never run against a device.

#pragma once

#include "MtpBackend.h"

#ifdef Q_OS_WIN

#include <QMutex>

namespace ncp::backup {

class MtpWpd : public MtpBackend
{
public:
    QString name() const override { return QStringLiteral("Windows Portable Devices"); }
    std::vector<MtpDevice> devices() override;
    std::vector<MtpFile> list(const MtpDevice &device, const std::atomic<bool> *cancel = nullptr) override;
    bool download(const MtpDevice &device, const MtpFile &file, const QString &localPath,
                  const std::atomic<bool> *cancel = nullptr) override;
    QImage thumbnail(const MtpDevice &device, const MtpFile &file, int maxPixels) override;

private:
    QMutex m_mutex;
};

} // namespace ncp::backup

#endif
