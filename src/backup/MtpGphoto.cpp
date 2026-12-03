// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MtpGphoto.h"

#ifdef NCP_HAVE_GPHOTO2

#include "LocalFiles.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutexLocker>
#include <QRegularExpression>

#include <gphoto2/gphoto2.h>

#include <fcntl.h>
#include <memory>
#include <unistd.h>

Q_LOGGING_CATEGORY(lcMtpGphoto, "ncp.mtp.gphoto2")

using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace {
const QString directoryModel = u"Directory Browse"_s;

struct ListDeleter
{
    void operator()(CameraList *list) const { gp_list_free(list); }
};
struct FileDeleter
{
    void operator()(CameraFile *file) const { gp_file_unref(file); }
};

QString joinFolder(const QString &folder, const QString &name)
{
    return folder.endsWith(u'/') ? folder + name : folder + u'/' + name;
}

/// `DCIM/100/IMG.JPG` → folder `/DCIM/100`, name `IMG.JPG`.
std::pair<QByteArray, QByteArray> split(const QString &path)
{
    const QString full = u'/' + path;
    const qsizetype slash = full.lastIndexOf(u'/');
    const QString folder = slash <= 0 ? u"/"_s : full.left(slash);
    return {folder.toUtf8(), full.mid(slash + 1).toUtf8()};
}
} // namespace

MtpGphoto::MtpGphoto()
    : m_context(gp_context_new())
{
}

MtpGphoto::~MtpGphoto()
{
    reset();
    if (m_context)
        gp_context_unref(m_context);
}

void MtpGphoto::reset()
{
    QMutexLocker lock(&m_mutex);
    for (const auto &id : m_cameras.keys())
        close(id);
}

void MtpGphoto::close(const QString &deviceId)
{
    if (Camera *camera = m_cameras.take(deviceId)) {
        gp_camera_exit(camera, m_context);
        gp_camera_unref(camera);
    }
}

std::vector<MtpDevice> MtpGphoto::devices()
{
    QMutexLocker lock(&m_mutex);
    std::vector<MtpDevice> result;
    std::vector<std::pair<QString, QString>> found; // model, port
    CameraList *raw = nullptr;
    if (gp_list_new(&raw) == GP_OK) {
        std::unique_ptr<CameraList, ListDeleter> list(raw);
        if (gp_camera_autodetect(list.get(), m_context) >= GP_OK) {
            for (int i = 0; i < gp_list_count(list.get()); ++i) {
                const char *model = nullptr;
                const char *port = nullptr;
                gp_list_get_name(list.get(), i, &model);
                gp_list_get_value(list.get(), i, &port);
                // linux-pass: "Mass Storage Camera" on a "disk:" port is a mounted card or camera volume with a DCIM
                // folder, which the card import finds already (it showed up twice, once as a phone).
                if (model && port && qstrncmp(port, "disk:", 5) != 0)
                    found.emplace_back(QString::fromUtf8(model), QString::fromUtf8(port));
            }
        }
    }
    // A folder as a virtual camera (gphoto2's "Directory Browse"), for trying the import without a device.
    for (const QString &folder : qEnvironmentVariable("NCP_GPHOTO2_DIRECTORY").split(u':', Qt::SkipEmptyParts))
        found.emplace_back(directoryModel, u"disk:"_s + folder);

    for (const auto &[model, port] : found) {
        MtpDevice device;
        device.model = model;
        device.port = port;
        device.label = model == directoryModel ? QFileInfo(port.mid(5)).fileName() : model;
        // The serial makes the id stable across USB ports; ask once per connection (needs the camera opened).
        const QString key = model + u'\n' + port;
        if (!m_serials.contains(key)) {
            QString serial;
            device.id = deviceId(model, port);
            if (Camera *camera = open(device)) {
                CameraText summary;
                if (gp_camera_get_summary(camera, &summary, m_context) >= GP_OK) {
                    static const QRegularExpression serialLine(u"Serial Number:\\s*(\\S+)"_s, QRegularExpression::CaseInsensitiveOption);
                    const auto match = serialLine.match(QString::fromUtf8(summary.text));
                    if (match.hasMatch())
                        serial = match.captured(1);
                }
                close(device.id);
            }
            m_serials.insert(key, serial);
        }
        const QString serial = m_serials.value(key);
        device.id = deviceId(model, serial.isEmpty() ? port : serial);
        result.push_back(device);
    }
    // Connections of devices that are gone.
    for (const auto &id : m_cameras.keys()) {
        if (std::none_of(result.begin(), result.end(), [&](const MtpDevice &d) { return d.id == id; }))
            close(id);
    }
    return result;
}

Camera *MtpGphoto::open(const MtpDevice &device)
{
    if (Camera *camera = m_cameras.value(device.id))
        return camera;
    Camera *camera = nullptr;
    if (gp_camera_new(&camera) < GP_OK)
        return nullptr;
    bool ok = false;
    CameraAbilitiesList *abilitiesList = nullptr;
    GPPortInfoList *ports = nullptr;
    if (gp_abilities_list_new(&abilitiesList) >= GP_OK && gp_abilities_list_load(abilitiesList, m_context) >= GP_OK) {
        const int index = gp_abilities_list_lookup_model(abilitiesList, device.model.toUtf8().constData());
        CameraAbilities abilities;
        if (index >= 0 && gp_abilities_list_get_abilities(abilitiesList, index, &abilities) >= GP_OK &&
            gp_camera_set_abilities(camera, abilities) >= GP_OK && gp_port_info_list_new(&ports) >= GP_OK &&
            gp_port_info_list_load(ports) >= GP_OK) {
            const QByteArray port = device.port.toUtf8();
            int portIndex = gp_port_info_list_lookup_path(ports, port.constData());
            if (portIndex < 0 && device.port.startsWith(u"disk:"_s)) {
                // A folder that is not a mounted volume: a port of its own.
                GPPortInfo info = nullptr;
                if (gp_port_info_new(&info) >= GP_OK) {
                    gp_port_info_set_type(info, GP_PORT_DISK);
                    gp_port_info_set_name(info, "Directory");
                    gp_port_info_set_path(info, port.constData());
                    gp_port_info_list_append(ports, info);
                    portIndex = gp_port_info_list_lookup_path(ports, port.constData());
                }
            }
            GPPortInfo info = nullptr;
            if (portIndex >= 0 && gp_port_info_list_get_info(ports, portIndex, &info) >= GP_OK &&
                gp_camera_set_port_info(camera, info) >= GP_OK)
                ok = gp_camera_init(camera, m_context) >= GP_OK;
        }
    }
    if (ports)
        gp_port_info_list_free(ports);
    if (abilitiesList)
        gp_abilities_list_free(abilitiesList);
    if (!ok) {
        qCInfo(lcMtpGphoto) << "cannot open" << device.model << device.port;
        gp_camera_unref(camera);
        return nullptr;
    }
    m_cameras.insert(device.id, camera);
    return camera;
}

void MtpGphoto::walk(Camera *camera, const QString &folder, int depth, std::vector<MtpFile> &out, const std::atomic<bool> *cancel)
{
    if (depth > 10 || (cancel && cancel->load()))
        return;
    const QByteArray folderUtf8 = folder.toUtf8();
    CameraList *raw = nullptr;
    if (gp_list_new(&raw) < GP_OK)
        return;
    std::unique_ptr<CameraList, ListDeleter> list(raw);
    if (gp_camera_folder_list_files(camera, folderUtf8.constData(), list.get(), m_context) >= GP_OK) {
        for (int i = 0; i < gp_list_count(list.get()); ++i) {
            const char *name = nullptr;
            gp_list_get_name(list.get(), i, &name);
            const QString fileName = QString::fromUtf8(name);
            if (!name || !LocalFiles::kindOf(fileName) || LocalFiles::isExcludedFileName(fileName))
                continue;
            MtpFile file;
            file.path = joinFolder(folder, fileName).mid(1);
            CameraFileInfo info;
            if (gp_camera_file_get_info(camera, folderUtf8.constData(), name, &info, m_context) >= GP_OK) {
                if (info.file.fields & GP_FILE_INFO_SIZE)
                    file.size = qint64(info.file.size);
                if (info.file.fields & GP_FILE_INFO_MTIME)
                    file.mtime = double(info.file.mtime);
            }
            out.push_back(file);
        }
    }
    gp_list_reset(list.get());
    if (gp_camera_folder_list_folders(camera, folderUtf8.constData(), list.get(), m_context) >= GP_OK) {
        QStringList folders;
        for (int i = 0; i < gp_list_count(list.get()); ++i) {
            const char *name = nullptr;
            gp_list_get_name(list.get(), i, &name);
            if (name && !LocalFiles::isExcludedFolderName(QString::fromUtf8(name)))
                folders.append(QString::fromUtf8(name));
        }
        for (const auto &sub : folders)
            walk(camera, joinFolder(folder, sub), depth + 1, out, cancel);
    }
}

std::vector<MtpFile> MtpGphoto::list(const MtpDevice &device, const std::atomic<bool> *cancel)
{
    QMutexLocker lock(&m_mutex);
    std::vector<MtpFile> files;
    if (Camera *camera = open(device))
        walk(camera, u"/"_s, 0, files, cancel);
    return files;
}

bool MtpGphoto::download(const MtpDevice &device, const MtpFile &file, const QString &localPath,
                         const std::atomic<bool> *cancel)
{
    QMutexLocker lock(&m_mutex);
    Camera *camera = open(device);
    if (!camera)
        return false;
    const auto [folder, name] = split(file.path);
    const QString partial = localPath + u".part"_s;
    const int fd = ::open(QFile::encodeName(partial).constData(), O_CREAT | O_WRONLY | O_TRUNC, 0600);
    if (fd < 0)
        return false;
    CameraFile *raw = nullptr;
    if (gp_file_new_from_fd(&raw, fd) < GP_OK) {
        ::close(fd);
        QFile::remove(partial);
        return false;
    }
    std::unique_ptr<CameraFile, FileDeleter> target(raw); // closes the descriptor
    // libgphoto2 asks the context between the pieces of a transfer whether to go on.
    if (cancel) {
        gp_context_set_cancel_func(
            m_context,
            [](GPContext *, void *data) {
                return static_cast<const std::atomic<bool> *>(data)->load() ? GP_CONTEXT_FEEDBACK_CANCEL
                                                                            : GP_CONTEXT_FEEDBACK_OK;
            },
            const_cast<std::atomic<bool> *>(cancel));
    }
    const bool ok = gp_camera_file_get(camera, folder.constData(), name.constData(), GP_FILE_TYPE_NORMAL, target.get(), m_context) >= GP_OK;
    if (cancel)
        gp_context_set_cancel_func(m_context, nullptr, nullptr);
    target.reset();
    if (!ok || (cancel && cancel->load()) || (file.size > 0 && QFileInfo(partial).size() != file.size)) {
        QFile::remove(partial);
        return false;
    }
    QFile::remove(localPath);
    if (!QFile::rename(partial, localPath))
        return false;
    if (file.mtime > 0) {
        QFile staged(localPath);
        if (staged.open(QIODevice::ReadWrite))
            staged.setFileTime(QDateTime::fromSecsSinceEpoch(qint64(file.mtime), QTimeZone::UTC), QFileDevice::FileModificationTime);
    }
    return true;
}

QImage MtpGphoto::thumbnail(const MtpDevice &device, const MtpFile &file, int maxPixels)
{
    QMutexLocker lock(&m_mutex);
    Camera *camera = open(device);
    if (!camera)
        return {};
    const auto [folder, name] = split(file.path);
    auto fetch = [&](CameraFileType type) -> QImage {
        CameraFile *raw = nullptr;
        if (gp_file_new(&raw) < GP_OK)
            return {};
        std::unique_ptr<CameraFile, FileDeleter> data(raw);
        if (gp_camera_file_get(camera, folder.constData(), name.constData(), type, data.get(), m_context) < GP_OK)
            return {};
        const char *bytes = nullptr;
        unsigned long size = 0;
        if (gp_file_get_data_and_size(data.get(), &bytes, &size) < GP_OK || !bytes)
            return {};
        QImage image = QImage::fromData(QByteArrayView(bytes, qsizetype(size)));
        if (!image.isNull() && maxPixels > 0 && std::max(image.width(), image.height()) > maxPixels)
            image = image.scaled(maxPixels, maxPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return image;
    };
    QImage image = fetch(GP_FILE_TYPE_PREVIEW);
    // No thumbnail on the device: the photo itself when it is small enough to read for a tile.
    if (image.isNull() && file.size > 0 && file.size < 25LL * 1024 * 1024 && LocalFiles::kindOf(QString::fromUtf8(name)) == MediaKind::Image)
        image = fetch(GP_FILE_TYPE_NORMAL);
    return image;
}

} // namespace ncp::backup

#endif
