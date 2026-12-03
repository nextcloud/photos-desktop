// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "MtpWpd.h"

#ifdef Q_OS_WIN

#include "LocalFiles.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutexLocker>

#include <windows.h>
// WIN32_LEAN_AND_MEAN leaves out OLE; PortableDevice.h needs PROPERTYKEY and PROPVARIANT first.
#include <ole2.h>
#include <propidl.h>
#include <propkeydef.h>
#include <PortableDeviceApi.h>
#include <PortableDevice.h>
#include <wrl/client.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

Q_LOGGING_CATEGORY(lcMtpWpd, "ncp.mtp.wpd")

using Microsoft::WRL::ComPtr;
using namespace Qt::StringLiterals;

namespace ncp::backup {

namespace {

/// COM for the calling thread, for the duration of one call.
struct ComScope
{
    HRESULT result;
    ComScope()
        : result(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
    {
    }
    ~ComScope()
    {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};

ComPtr<IPortableDevice> openDevice(const QString &pnpId)
{
    ComPtr<IPortableDeviceValues> client;
    if (FAILED(CoCreateInstance(CLSID_PortableDeviceValues, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&client))))
        return {};
    client->SetStringValue(WPD_CLIENT_NAME, L"Nextcloud Photos");
    client->SetUnsignedIntegerValue(WPD_CLIENT_MAJOR_VERSION, 1);
    client->SetUnsignedIntegerValue(WPD_CLIENT_MINOR_VERSION, 0);
    client->SetUnsignedIntegerValue(WPD_CLIENT_REVISION, 0);
    client->SetUnsignedIntegerValue(WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE, SECURITY_IMPERSONATION);
    client->SetUnsignedIntegerValue(WPD_CLIENT_DESIRED_ACCESS, GENERIC_READ);
    ComPtr<IPortableDevice> device;
    if (FAILED(CoCreateInstance(CLSID_PortableDeviceFTM, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&device))))
        return {};
    const std::wstring id = pnpId.toStdWString();
    if (FAILED(device->Open(id.c_str(), client.Get()))) {
        qCInfo(lcMtpWpd) << "cannot open" << pnpId;
        return {};
    }
    return device;
}

QString stringValue(IPortableDeviceValues *values, REFPROPERTYKEY key)
{
    LPWSTR text = nullptr;
    if (FAILED(values->GetStringValue(key, &text)) || !text)
        return {};
    const QString result = QString::fromWCharArray(text);
    CoTaskMemFree(text);
    return result;
}

double dateValue(IPortableDeviceValues *values, REFPROPERTYKEY key)
{
    PROPVARIANT value;
    PropVariantInit(&value);
    double result = 0;
    if (SUCCEEDED(values->GetValue(key, &value)) && value.vt == VT_DATE) {
        SYSTEMTIME st;
        if (VariantTimeToSystemTime(value.date, &st)) {
            // WPD dates are the device's local time.
            const QDateTime time(QDate(st.wYear, st.wMonth, st.wDay), QTime(st.wHour, st.wMinute, st.wSecond));
            result = double(time.toSecsSinceEpoch());
        }
    }
    PropVariantClear(&value);
    return result;
}

struct Walker
{
    IPortableDeviceContent *content;
    IPortableDeviceProperties *properties;
    IPortableDeviceKeyCollection *keys;
    const std::atomic<bool> *cancel;
    std::vector<MtpFile> &out;

    void walk(const std::wstring &parent, const QString &path, int depth)
    {
        if (depth > 12 || (cancel && cancel->load()))
            return;
        ComPtr<IEnumPortableDeviceObjectIDs> objects;
        if (FAILED(content->EnumObjects(0, parent.c_str(), nullptr, &objects)))
            return;
        for (;;) {
            PWSTR ids[64] = {};
            DWORD fetched = 0;
            const HRESULT hr = objects->Next(64, ids, &fetched);
            for (DWORD i = 0; i < fetched; ++i) {
                visit(ids[i], path, depth);
                CoTaskMemFree(ids[i]);
            }
            if (hr != S_OK || fetched == 0)
                break;
        }
    }

    void visit(PWSTR objectId, const QString &path, int depth)
    {
        ComPtr<IPortableDeviceValues> values;
        if (FAILED(properties->GetValues(objectId, keys, &values)))
            return;
        GUID type = GUID_NULL;
        values->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &type);
        QString name = stringValue(values.Get(), WPD_OBJECT_ORIGINAL_FILE_NAME);
        if (name.isEmpty())
            name = stringValue(values.Get(), WPD_OBJECT_NAME);
        if (name.isEmpty())
            return;
        const QString child = path.isEmpty() ? name : path + u'/' + name;
        if (IsEqualGUID(type, WPD_CONTENT_TYPE_FOLDER) || IsEqualGUID(type, WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT)) {
            if (!LocalFiles::isExcludedFolderName(name))
                walk(objectId, child, depth + 1);
            return;
        }
        if (!LocalFiles::kindOf(name) || LocalFiles::isExcludedFileName(name))
            return;
        MtpFile file;
        file.path = child;
        file.objectId = QString::fromWCharArray(objectId);
        ULONGLONG size = 0;
        if (SUCCEEDED(values->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &size)))
            file.size = qint64(size);
        file.mtime = dateValue(values.Get(), WPD_OBJECT_DATE_MODIFIED);
        if (file.mtime <= 0)
            file.mtime = dateValue(values.Get(), WPD_OBJECT_DATE_CREATED);
        out.push_back(file);
    }
};

/// Reads a resource of an object into `sink`; false on any failure.
bool readResource(IPortableDevice *device, const QString &objectId, REFPROPERTYKEY resource, qint64 limit,
                  const std::function<bool(const char *, qint64)> &sink)
{
    ComPtr<IPortableDeviceContent> content;
    ComPtr<IPortableDeviceResources> resources;
    if (FAILED(device->Content(&content)) || FAILED(content->Transfer(&resources)))
        return false;
    DWORD optimal = 0;
    ComPtr<IStream> stream;
    const std::wstring id = objectId.toStdWString();
    if (FAILED(resources->GetStream(id.c_str(), resource, STGM_READ, &optimal, &stream)))
        return false;
    std::vector<char> buffer(std::max<DWORD>(optimal, 256 * 1024));
    qint64 total = 0;
    for (;;) {
        ULONG read = 0;
        const HRESULT hr = stream->Read(buffer.data(), ULONG(buffer.size()), &read);
        if (FAILED(hr))
            return false;
        if (read == 0)
            break;
        total += read;
        if (limit > 0 && total > limit)
            return false;
        if (!sink(buffer.data(), qint64(read)))
            return false;
        if (hr == S_FALSE)
            break;
    }
    return true;
}

} // namespace

std::vector<MtpDevice> MtpWpd::devices()
{
    QMutexLocker lock(&m_mutex);
    ComScope com;
    std::vector<MtpDevice> result;
    ComPtr<IPortableDeviceManager> manager;
    if (FAILED(CoCreateInstance(CLSID_PortableDeviceManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager))))
        return result;
    manager->RefreshDeviceList();
    DWORD count = 0;
    if (FAILED(manager->GetDevices(nullptr, &count)) || count == 0)
        return result;
    std::vector<PWSTR> ids(count, nullptr);
    if (FAILED(manager->GetDevices(ids.data(), &count)))
        return result;
    for (DWORD i = 0; i < count; ++i) {
        const QString pnpId = QString::fromWCharArray(ids[i]);
        DWORD length = 0;
        QString label;
        if (SUCCEEDED(manager->GetDeviceFriendlyName(ids[i], nullptr, &length)) && length > 0) {
            std::vector<WCHAR> name(length + 1, 0);
            if (SUCCEEDED(manager->GetDeviceFriendlyName(ids[i], name.data(), &length)))
                label = QString::fromWCharArray(name.data());
        }
        CoTaskMemFree(ids[i]);
        MtpDevice device;
        // The PnP id of a USB device carries its serial: stable across ports.
        device.id = deviceId(u"wpd"_s, pnpId.toLower());
        device.label = label.isEmpty() ? QCoreApplication::translate("MtpWpd", "Phone or camera") : label;
        device.model = u"wpd"_s;
        device.port = pnpId;
        result.push_back(device);
    }
    return result;
}

std::vector<MtpFile> MtpWpd::list(const MtpDevice &device, const std::atomic<bool> *cancel)
{
    QMutexLocker lock(&m_mutex);
    ComScope com;
    std::vector<MtpFile> files;
    const auto portable = openDevice(device.port);
    if (!portable)
        return files;
    ComPtr<IPortableDeviceContent> content;
    ComPtr<IPortableDeviceProperties> properties;
    ComPtr<IPortableDeviceKeyCollection> keys;
    if (FAILED(portable->Content(&content)) || FAILED(content->Properties(&properties)) ||
        FAILED(CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&keys))))
        return files;
    for (const PROPERTYKEY &key : {WPD_OBJECT_CONTENT_TYPE, WPD_OBJECT_ORIGINAL_FILE_NAME, WPD_OBJECT_NAME, WPD_OBJECT_SIZE,
                                   WPD_OBJECT_DATE_MODIFIED, WPD_OBJECT_DATE_CREATED})
        keys->Add(key);
    Walker walker{content.Get(), properties.Get(), keys.Get(), cancel, files};
    walker.walk(WPD_DEVICE_OBJECT_ID, QString(), 0);
    portable->Close();
    return files;
}

bool MtpWpd::download(const MtpDevice &device, const MtpFile &file, const QString &localPath,
                      const std::atomic<bool> *cancel)
{
    QMutexLocker lock(&m_mutex);
    ComScope com;
    const auto portable = openDevice(device.port);
    if (!portable || file.objectId.isEmpty())
        return false;
    const QString partial = localPath + u".part"_s;
    QFile out(partial);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    // Stops between the pieces the device sends when the import is cancelled.
    const auto sink = [&out, cancel](const char *data, qint64 size) {
        return !(cancel && cancel->load()) && out.write(data, size) == size;
    };
    const bool ok = readResource(portable.Get(), file.objectId, WPD_RESOURCE_DEFAULT, 0, sink);
    out.close();
    portable->Close();
    if (!ok || (file.size > 0 && QFileInfo(partial).size() != file.size)) {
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

QImage MtpWpd::thumbnail(const MtpDevice &device, const MtpFile &file, int maxPixels)
{
    QMutexLocker lock(&m_mutex);
    ComScope com;
    const auto portable = openDevice(device.port);
    if (!portable || file.objectId.isEmpty())
        return {};
    QByteArray bytes;
    auto append = [&bytes](const char *data, qint64 size) {
        bytes.append(data, size);
        return true;
    };
    if (!readResource(portable.Get(), file.objectId, WPD_RESOURCE_THUMBNAIL, 4 * 1024 * 1024, append)) {
        bytes.clear();
        if (LocalFiles::kindOf(file.path) == MediaKind::Image && file.size > 0 && file.size < 25LL * 1024 * 1024)
            readResource(portable.Get(), file.objectId, WPD_RESOURCE_DEFAULT, 25LL * 1024 * 1024, append);
    }
    portable->Close();
    QImage image = QImage::fromData(bytes);
    if (!image.isNull() && maxPixels > 0 && std::max(image.width(), image.height()) > maxPixels)
        image = image.scaled(maxPixels, maxPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

} // namespace ncp::backup

#endif
