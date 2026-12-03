// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// `image://mtp/<device id>/<path on the device>?max=N&object=…&size=…`: thumbnails of a camera's or phone's photos
// for the Import window (SPEC §7.18), read from the device through `MtpBackend` on a thread of their own (one device
// answers one request at a time, so the global pool is not blocked).

#pragma once

#include <QQuickAsyncImageProvider>
#include <QThreadPool>

namespace ncp::ui {

class MtpImageProvider : public QQuickAsyncImageProvider
{
public:
    MtpImageProvider();
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    QThreadPool m_pool;
};

} // namespace ncp::ui
