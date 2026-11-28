// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosBackup/CardImport/CardImportPlan.swift.

#include "DeviceImport.h"
#include "BackupLedger.h"
#include "BackupRemote.h"
#include "LocalFiles.h"
#include "WatchDevices.h"

#include "store/AccountStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QStorageInfo>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

Q_LOGGING_CATEGORY(lcDevices, "ncp.backup.devices")

using namespace Qt::StringLiterals;

namespace ncp::backup {

QString toString(DeviceItem::Mark mark)
{
    switch (mark) {
    case DeviceItem::Mark::New: return u"new"_s;
    case DeviceItem::Mark::OnServer: return u"onServer"_s;
    case DeviceItem::Mark::ImportedBefore: return u"importedBefore"_s;
    }
    return u"new"_s;
}

DeviceWatcher::DeviceWatcher(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<Device>();
    connect(&m_timer, &QTimer::timeout, this, &DeviceWatcher::poll);
    // capture: woken by the system (UDisks2, Windows device notifications); polling stays as the fallback.
    m_notifier = WatchDevices::create(this);
    if (m_notifier)
        connect(m_notifier, &WatchDevices::changed, this, &DeviceWatcher::wake);
    connect(&m_watcher, &QFutureWatcher<std::vector<Device>>::finished, this, [this] {
        const auto found = m_watcher.result();
        bool changed = false;
        for (const auto &device : found) {
            if (std::none_of(m_devices.begin(), m_devices.end(), [&](const Device &d) { return d.id == device.id; })) {
                changed = true;
                // Devices that are there at start are listed, but do not announce themselves.
                if (!m_first)
                    Q_EMIT deviceAdded(device);
            }
        }
        for (const auto &device : m_devices) {
            if (std::none_of(found.begin(), found.end(), [&](const Device &d) { return d.id == device.id; })) {
                changed = true;
                Q_EMIT deviceRemoved(device.id);
            }
        }
        m_devices = found;
        m_first = false;
        if (changed)
            Q_EMIT devicesChanged();
    });
}

void DeviceWatcher::start(int intervalMs)
{
    // With system notifications the poll is only a safety net (phones over MTP on Linux are found by it).
    m_timer.start(m_notifier ? std::max(intervalMs, 10'000) : intervalMs);
    poll();
}

void DeviceWatcher::stop()
{
    m_timer.stop();
}

void DeviceWatcher::wake()
{
    // A volume is mounted a moment after the device appears.
    poll();
    QTimer::singleShot(2000, this, &DeviceWatcher::poll);
    QTimer::singleShot(6000, this, &DeviceWatcher::poll);
}

MtpDevice DeviceWatcher::mtpDevice(const Device &device)
{
    return MtpDevice{device.id, device.label, device.mtpModel, device.mtpPort};
}

void DeviceWatcher::poll()
{
    if (m_watcher.isRunning())
        return;
    m_watcher.setFuture(QtConcurrent::run(&DeviceWatcher::scan));
}

QString DeviceWatcher::deviceId(const QString &name, const QString &fileSystem, qint64 size, const QString &root)
{
    const QByteArray key = name.toUtf8() + '\n' + fileSystem.toUtf8() + '\n' + QByteArray::number(size) + '\n' + root.toUtf8();
    return u"device:"_s + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(16));
}

std::vector<Device> DeviceWatcher::scan()
{
    std::vector<Device> result;
    auto dcimOf = [](const QString &root) -> QString {
        for (const QString &name : {u"DCIM"_s, u"dcim"_s}) {
            const QString path = QDir(root).filePath(name);
            if (QFileInfo(path).isDir())
                return path;
        }
        return {};
    };
    // Test roots: folders that stand in for a card.
    for (const QString &root : qEnvironmentVariable("NCP_DEVICE_ROOT").split(u':', Qt::SkipEmptyParts)) {
        const QString dcim = dcimOf(root);
        if (dcim.isEmpty())
            continue;
        result.push_back({deviceId(QFileInfo(root).fileName(), u"test"_s, 0, root), QFileInfo(root).fileName(), root, dcim});
    }
    const QString systemRoot = QStorageInfo::root().rootPath();
    for (const QStorageInfo &volume : QStorageInfo::mountedVolumes()) {
        if (!volume.isValid() || !volume.isReady() || volume.rootPath() == systemRoot)
            continue;
        const QString root = volume.rootPath();
#if defined(Q_OS_MACOS)
        const bool removable = root.startsWith(u"/Volumes/"_s);
#elif defined(Q_OS_LINUX)
        const bool removable = root.startsWith(u"/media/"_s) || root.startsWith(u"/run/media/"_s) || root.startsWith(u"/mnt/"_s);
#else
        const bool removable = true; // Windows: any drive but the system drive.
#endif
        if (!removable)
            continue;
        const QString dcim = dcimOf(root);
        if (dcim.isEmpty())
            continue;
        const QString label = volume.displayName().isEmpty() ? QFileInfo(root).fileName() : volume.displayName();
        result.push_back({deviceId(volume.name(), QString::fromLatin1(volume.fileSystemType()), volume.bytesTotal(), root), label,
                          root, dcim});
    }
    // capture: cameras and phones over MTP/PTP.
    if (auto *mtp = MtpBackend::instance()) {
        const auto cameras = mtp->devices();
        MtpBackend::remember(cameras);
        for (const auto &camera : cameras)
            result.push_back(Device{camera.id, camera.label, {}, {}, camera.model, camera.port});
    }
    return result;
}

namespace DeviceCatalog {

std::vector<DeviceItem> scan(const Device &device, const QString &databasePath, const net::ServerConnection &connection,
                             const ServerFeatures &features, const std::atomic<bool> *cancel)
{
    std::vector<DeviceItem> items;
    std::vector<LocalFile> files;
    std::vector<MtpFile> mtpFiles;
    if (device.isMtp()) {
        // capture: a camera or phone: its listing instead of a folder walk.
        if (auto *mtp = MtpBackend::instance())
            mtpFiles = mtp->list(DeviceWatcher::mtpDevice(device), cancel);
    } else {
        LocalFiles::WalkOptions options;
        options.sourceId = device.id;
        options.root = device.dcimPath;
        options.cancel = cancel;
        files = LocalFiles::walk(options);
    }
    const QDir root(device.rootPath);
    std::unique_ptr<store::AccountStore> store;
    std::unique_ptr<BackupLedger> ledger;
    QHash<QString, LedgerEntry> rows;
    if (!databasePath.isEmpty()) {
        store = std::make_unique<store::AccountStore>(databasePath);
        ledger = std::make_unique<BackupLedger>(store->db());
        rows = ledger->entries(device.id);
    }
    for (const auto &file : files) {
        if (cancel && cancel->load())
            return {};
        DeviceItem item;
        item.absolutePath = file.absolutePath;
        item.relativePath = root.relativeFilePath(file.absolutePath);
        item.name = file.name();
        item.size = file.size;
        item.mtime = file.mtime;
        item.kind = file.kind;
        const auto row = rows.constFind(item.relativePath);
        if (row != rows.constEnd() && row->size == file.size && row->captureTime) {
            item.captureTime = *row->captureTime;
            if (row->isDone())
                item.mark = row->matchedBy == MatchReason::OwnUpload || row->state == LedgerState::Uploaded
                                ? DeviceItem::Mark::ImportedBefore
                                : DeviceItem::Mark::OnServer;
        } else {
            item.captureTime = MediaInfo::read(file.absolutePath, file.kind, file.mtime).captureTime;
        }
        item.day = QDateTime::fromSecsSinceEpoch(qint64(item.captureTime)).date().toString(Qt::ISODate);
        items.push_back(item);
    }
    for (const auto &file : mtpFiles) {
        if (cancel && cancel->load())
            return {};
        DeviceItem item;
        item.relativePath = file.path;
        item.name = file.path.section(u'/', -1);
        item.size = file.size;
        item.mtime = file.mtime;
        item.kind = LocalFiles::kindOf(item.name).value_or(MediaKind::Image);
        item.objectId = file.objectId;
        // Cameras put the capture time in the file's time; the ledger knows the EXIF time after an import.
        item.captureTime = file.mtime;
        const auto row = rows.constFind(item.relativePath);
        if (row != rows.constEnd() && row->size == file.size) {
            item.captureTime = row->captureTime.value_or(file.mtime);
            if (row->isDone())
                item.mark = row->matchedBy == MatchReason::OwnUpload || row->state == LedgerState::Uploaded
                                ? DeviceItem::Mark::ImportedBefore
                                : DeviceItem::Mark::OnServer;
        }
        item.day = QDateTime::fromSecsSinceEpoch(qint64(item.captureTime)).date().toString(Qt::ISODate);
        items.push_back(item);
    }
    // "Already on your Nextcloud": layer 4 against the server, 200 files per SEARCH.
    if (!connection.serverUrl.isEmpty()) {
        BackupRemote remote(connection, features);
        std::vector<DeviceItem *> open;
        for (auto &item : items) {
            if (item.mark == DeviceItem::Mark::New)
                open.push_back(&item);
        }
        std::sort(open.begin(), open.end(), [](const DeviceItem *a, const DeviceItem *b) { return a->captureTime < b->captureTime; });
        for (size_t from = 0; from < open.size(); from += 200) {
            if (cancel && cancel->load())
                return {};
            std::vector<LocalResource> locals;
            double start = std::numeric_limits<double>::max(), end = std::numeric_limits<double>::lowest();
            for (size_t i = from; i < std::min(open.size(), from + 200); ++i) {
                const DeviceItem *item = open[i];
                LocalResource r;
                r.localIdentifier = item->relativePath;
                r.kind = item->kind;
                r.createdAt = item->captureTime;
                r.originalName = item->name;
                r.byteSize = item->size;
                if (BackupMatcher::isRawName(item->name))
                    r.rendition = LocalResource::Rendition::Raw;
                locals.push_back(r);
                start = std::min(start, r.createdAt);
                end = std::max(end, r.createdAt);
            }
            try {
                BackupMatcher::Index index(remote.candidates(start - 2, end + 2), locals);
                for (size_t i = 0; i < locals.size(); ++i) {
                    if (index.match(locals[i]))
                        open[from + i]->mark = DeviceItem::Mark::OnServer;
                }
            } catch (const net::NetworkError &error) {
                qCInfo(lcDevices) << "device check against the server failed:" << error.description();
                break;
            }
        }
    }
    std::sort(items.begin(), items.end(), [](const DeviceItem &a, const DeviceItem &b) { return a.captureTime > b.captureTime; });
    return items;
}

} // namespace DeviceCatalog

} // namespace ncp::backup
