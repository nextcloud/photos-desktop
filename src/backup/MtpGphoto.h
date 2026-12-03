// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// MTP/PTP through libgphoto2 (SPEC §7.18; Linux and the Mac development build): Android phones (MTP), iPhones and
// cameras (PTP). One connection per device, opened on first use and kept; every call holds the backend's lock
// (libgphoto2 is not thread-safe per camera).

#pragma once

#include "MtpBackend.h"

#ifdef NCP_HAVE_GPHOTO2

#include <QHash>
#include <QMutex>

struct _Camera;
struct _GPContext;

namespace ncp::backup {

class MtpGphoto : public MtpBackend
{
public:
    MtpGphoto();
    ~MtpGphoto() override;

    QString name() const override { return QStringLiteral("libgphoto2"); }
    std::vector<MtpDevice> devices() override;
    std::vector<MtpFile> list(const MtpDevice &device, const std::atomic<bool> *cancel = nullptr) override;
    bool download(const MtpDevice &device, const MtpFile &file, const QString &localPath,
                  const std::atomic<bool> *cancel = nullptr) override;
    QImage thumbnail(const MtpDevice &device, const MtpFile &file, int maxPixels) override;
    void reset() override;

private:
    _Camera *open(const MtpDevice &device);
    void close(const QString &deviceId);
    void walk(_Camera *camera, const QString &folder, int depth, std::vector<MtpFile> &out, const std::atomic<bool> *cancel);

    QMutex m_mutex;
    _GPContext *m_context = nullptr;
    QHash<QString, _Camera *> m_cameras; // device id → open camera
    QHash<QString, QString> m_serials;   // model + port → serial (asked once per connection)
};

} // namespace ncp::backup

#endif
