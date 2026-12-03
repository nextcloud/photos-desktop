// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Cameras and phones over MTP/PTP (SPEC §7.18): listing their photos and videos and reading them. libgphoto2 on Linux
// and the Mac development build (`MtpGphoto`, optional pkg-config dependency `libgphoto2`), Windows Portable Devices
// on Windows (`MtpWpd`). Devices are not mounted as folders, so the Import window lists them through this interface;
// a file is copied to a staging folder in the cache right before its upload and removed after it (SPEC §7.18: MTP has
// no partial reads the uploader could use). Every call blocks; the backends serialise access to a device themselves.

#pragma once

#include <QImage>
#include <QString>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

namespace ncp::backup {

struct MtpDevice
{
    /// `device:mtp-<hash of model and serial (or port)>`, stable across plug-ins where the device has a serial.
    QString id;
    QString label;
    /// Backend-specific address (gphoto2: model + port; WPD: the PnP device id).
    QString model;
    QString port;
    bool operator==(const MtpDevice &) const = default;
};

struct MtpFile
{
    /// Path on the device without a leading slash (`DCIM/100APPLE/IMG_0001.HEIC`); the ledger's relative path.
    QString path;
    qint64 size = 0;
    /// Unix seconds (cameras put the capture time here).
    double mtime = 0;
    /// Backend-specific object id (WPD); empty for gphoto2 (the path is the id).
    QString objectId;
};

class MtpBackend
{
public:
    virtual ~MtpBackend() = default;

    /// The backend of this build (gphoto2 or WPD), or null when there is none.
    static MtpBackend *instance();
    /// For tests: replaces the backend (null restores the build's).
    static void setInstance(MtpBackend *backend);

    virtual QString name() const = 0;
    /// Cameras and phones connected now (plus `NCP_GPHOTO2_DIRECTORY`, a folder as gphoto2's "Directory Browse"
    /// virtual camera, for tests without a device).
    virtual std::vector<MtpDevice> devices() = 0;
    /// Photos and videos on the device, any folder (hidden and system folders skipped).
    virtual std::vector<MtpFile> list(const MtpDevice &device, const std::atomic<bool> *cancel = nullptr) = 0;
    /// Copies a file to `localPath` (its folder exists) and sets its modification time to the device's. Stops (false,
    /// nothing left behind) when `cancel` is set, between the pieces the device sends where the API allows.
    virtual bool download(const MtpDevice &device, const MtpFile &file, const QString &localPath,
                          const std::atomic<bool> *cancel = nullptr) = 0;
    /// The device's own thumbnail when it has one, else a picture from the file (small files only); null on failure.
    virtual QImage thumbnail(const MtpDevice &device, const MtpFile &file, int maxPixels) = 0;
    /// Forget open connections (a device was unplugged).
    virtual void reset() {}

    /// The devices of the last listing (DeviceWatcher keeps it current), for the thumbnail provider.
    static void remember(const std::vector<MtpDevice> &devices);
    static std::optional<MtpDevice> known(const QString &deviceId);

    /// `device:mtp-<hash>` of a model and its serial or port.
    static QString deviceId(const QString &model, const QString &serialOrPort);
    /// The staging copy of a device's file below `root`: `<root>/<device id>/<safeRelativePath(path)>`.
    static QString stagingPath(const QString &root, const QString &deviceId, const QString &path);

    /// A file or folder name a device reported, made safe as one local name: `/`, `\`, `:`, NUL, control characters
    /// and the other characters Windows refuses become `_`, as do trailing dots and spaces (so `.` and `..` cannot
    /// stay); Windows device names (`CON`, `NUL.txt`, `COM1`…) get a leading `_`; an empty name becomes `_`.
    static QString safeName(const QString &name);
    /// A device path (`DCIM/100APPLE/IMG_0001.HEIC`) as a relative local path of safe names; empty segments are left
    /// out. Empty when nothing is left.
    static QString safeRelativePath(const QString &devicePath);
    /// Whether `path` lies strictly below the existing folder `root`, also after resolving symbolic links of the part
    /// of `path` that exists. Checked before anything is created, written or removed there.
    static bool isInside(const QString &root, const QString &path);
};

} // namespace ncp::backup
