// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Import from cameras, memory cards and phones (SPEC §7.18): detection of removable volumes with a `DCIM` folder
// (QStorageInfo, polled and woken by UDisks2 on Linux and device notifications on Windows) and of cameras and phones
// over MTP/PTP (`MtpBackend`: libgphoto2, Windows Portable Devices), and the
// catalog the Import window shows: the device's photos and videos grouped by day, each marked New, Already on your
// Nextcloud (matcher, §8.1.4) or Imported before (ledger).

#pragma once

#include "BackupMatcher.h"
#include "MtpBackend.h"
#include "net/Client.h"

#include <QFutureWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <vector>

namespace ncp::backup {

class WatchDevices;

struct Device
{
    /// `device:<hash of volume name, file system and size>` (a stand-in for the serial QStorageInfo does not give).
    QString id;
    QString label;
    QString rootPath;
    QString dcimPath;
    /// capture: a camera or phone over MTP/PTP (no folder; files through `MtpBackend`).
    QString mtpModel;
    QString mtpPort;
    bool isMtp() const { return !mtpModel.isEmpty(); }
    bool operator==(const Device &) const = default;
};

class DeviceWatcher : public QObject
{
    Q_OBJECT
public:
    explicit DeviceWatcher(QObject *parent = nullptr);
    const std::vector<Device> &devices() const { return m_devices; }
    void start(int intervalMs = 3000);
    void stop();
    /// Volumes that count as devices: removable mounts with a DCIM folder, plus the folders in `NCP_DEVICE_ROOT`
    /// (`:`-separated; for tests without a card). Blocking (touches the file system).
    static std::vector<Device> scan();
    /// capture: the MTP/PTP device of a Device.
    static MtpDevice mtpDevice(const Device &device);
    static QString deviceId(const QString &name, const QString &fileSystem, qint64 size, const QString &root);

Q_SIGNALS:
    void deviceAdded(const ncp::backup::Device &device);
    void deviceRemoved(const QString &deviceId);
    void devicesChanged();

private:
    void poll();
    /// capture: a system notification (UDisks2, Windows device events): look now and again while a volume mounts.
    void wake();
    WatchDevices *m_notifier = nullptr;
    QTimer m_timer;
    QFutureWatcher<std::vector<Device>> m_watcher;
    std::vector<Device> m_devices;
    bool m_first = true;
};

/// One photo or video on a device.
struct DeviceItem
{
    enum class Mark { New, OnServer, ImportedBefore };
    QString relativePath;
    QString absolutePath;
    QString name;
    qint64 size = 0;
    double mtime = 0;
    double captureTime = 0;
    MediaKind kind = MediaKind::Image;
    Mark mark = Mark::New;
    /// `yyyy-MM-dd` of the capture time (local).
    QString day;
    /// capture: MTP/PTP devices: the backend's object id (WPD) and the file's modification time on the device.
    QString objectId;
};
QString toString(DeviceItem::Mark mark);

namespace DeviceCatalog {
/// The media files below the device's DCIM folder (relative to its root), newest first, with marks. Asks the ledger
/// of the backup account and the server (one SEARCH per 200 files). Blocking; for a worker thread.
std::vector<DeviceItem> scan(const Device &device, const QString &databasePath, const net::ServerConnection &connection,
                             const ServerFeatures &features, const std::atomic<bool> *cancel = nullptr);
} // namespace DeviceCatalog

} // namespace ncp::backup

Q_DECLARE_METATYPE(ncp::backup::Device)
