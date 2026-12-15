// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShellWinDrag.h"

#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>

#include "PhotoDrag.h"
#include "domain/ShellDragOut.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QtGui/qwindowsmimeconverter.h>

#include <cstddef>
#include <cstring>

Q_LOGGING_CATEGORY(lcShellWinDrag, "ncp.shell.windrag")

namespace ncp::ui::ShellWinDrag {

namespace {

namespace DragOut = domain::ShellDragOut;

// The descriptor is built byte for byte by ShellDragOut (tested on every platform); it must match the SDK's layout.
static_assert(sizeof(FILEDESCRIPTORW) == size_t(DragOut::descriptorSize));
static_assert(offsetof(FILEDESCRIPTORW, dwFlags) == size_t(DragOut::descriptorFlagsOffset));
static_assert(offsetof(FILEDESCRIPTORW, dwFileAttributes) == size_t(DragOut::descriptorAttributesOffset));
static_assert(offsetof(FILEDESCRIPTORW, ftLastWriteTime) == size_t(DragOut::descriptorWriteTimeOffset));
static_assert(offsetof(FILEDESCRIPTORW, nFileSizeHigh) == size_t(DragOut::descriptorSizeHighOffset));
static_assert(offsetof(FILEDESCRIPTORW, nFileSizeLow) == size_t(DragOut::descriptorSizeLowOffset));
static_assert(offsetof(FILEDESCRIPTORW, cFileName) == size_t(DragOut::descriptorNameOffset));
static_assert(offsetof(FILEGROUPDESCRIPTORW, fgd) == size_t(4));
static_assert(DragOut::descriptorFlags == quint32(FD_ATTRIBUTES | FD_WRITESTIME | FD_FILESIZE | FD_PROGRESSUI));

FORMATETC formatEtc(CLIPFORMAT format, DWORD tymed)
{
    FORMATETC result{};
    result.cfFormat = format;
    result.ptd = nullptr;
    result.dwAspect = DVASPECT_CONTENT;
    result.lindex = -1;
    result.tymed = tymed;
    return result;
}

HGLOBAL globalCopy(const QByteArray &bytes)
{
    HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, SIZE_T(bytes.size()));
    if (!handle)
        return nullptr;
    if (void *target = GlobalLock(handle)) {
        std::memcpy(target, bytes.constData(), size_t(bytes.size()));
        GlobalUnlock(handle);
        return handle;
    }
    GlobalFree(handle);
    return nullptr;
}

class Converter : public QWindowsMimeConverter
{
public:
    Converter()
        : m_descriptor(CLIPFORMAT(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW)))
        , m_contents(CLIPFORMAT(RegisterClipboardFormatW(CFSTR_FILECONTENTS)))
    {
    }

    // From Qt (drags out of the app).
    bool canConvertFromMime(const FORMATETC &formatetc, const QMimeData *mimeData) const override
    {
        const auto *data = virtualData(mimeData);
        if (!data)
            return false;
        if (formatetc.cfFormat == m_descriptor)
            return (formatetc.tymed & TYMED_HGLOBAL) != 0;
        if (formatetc.cfFormat == m_contents)
            return (formatetc.tymed & (TYMED_ISTREAM | TYMED_HGLOBAL)) != 0 &&
                   formatetc.lindex >= -1 && formatetc.lindex < LONG(data->entries.size());
        return false;
    }

    bool convertFromMime(const FORMATETC &formatetc, const QMimeData *mimeData, STGMEDIUM *pmedium) const override
    {
        const auto *data = virtualData(mimeData);
        if (!data || !pmedium)
            return false;
        if (formatetc.cfFormat == m_descriptor && (formatetc.tymed & TYMED_HGLOBAL)) {
            HGLOBAL handle = globalCopy(DragOut::fileGroupDescriptor(data->entries));
            if (!handle)
                return false;
            pmedium->tymed = TYMED_HGLOBAL;
            pmedium->hGlobal = handle;
            pmedium->pUnkForRelease = nullptr;
            return true;
        }
        if (formatetc.cfFormat != m_contents || formatetc.lindex < 0 || formatetc.lindex >= LONG(data->entries.size()) ||
            !data->fetch)
            return false;
        // The drop: download the file now (or take the local copy), then hand Explorer a stream on it.
        const QString path = data->fetch(int(formatetc.lindex));
        if (path.isEmpty())
            return false;
        const QString native = QDir::toNativeSeparators(path);
        if (formatetc.tymed & TYMED_ISTREAM) {
            IStream *stream = nullptr;
            const HRESULT hr = SHCreateStreamOnFileEx(reinterpret_cast<LPCWSTR>(native.utf16()), STGM_READ | STGM_SHARE_DENY_NONE,
                                                      FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, &stream);
            if (SUCCEEDED(hr) && stream) {
                pmedium->tymed = TYMED_ISTREAM;
                pmedium->pstm = stream;
                pmedium->pUnkForRelease = nullptr;
                return true;
            }
            qCWarning(lcShellWinDrag) << "no stream on" << native << Qt::hex << hr;
        }
        if (formatetc.tymed & TYMED_HGLOBAL) {
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly) || file.size() > qint64(1) << 31)
                return false;
            HGLOBAL handle = globalCopy(file.readAll());
            if (!handle)
                return false;
            pmedium->tymed = TYMED_HGLOBAL;
            pmedium->hGlobal = handle;
            pmedium->pUnkForRelease = nullptr;
            return true;
        }
        return false;
    }

    QList<FORMATETC> formatsForMime(const QString &mimeType, const QMimeData *mimeData) const override
    {
        if (mimeType != PhotoDrag::virtualFilesMimeType || !virtualData(mimeData))
            return {};
        return {formatEtc(m_descriptor, TYMED_HGLOBAL), formatEtc(m_contents, TYMED_ISTREAM | TYMED_HGLOBAL)};
    }

    // To Qt (drops into the app): not this converter's business.
    bool canConvertToMime(const QString &, IDataObject *) const override { return false; }
    QVariant convertToMime(const QString &, IDataObject *, QMetaType) const override { return {}; }
    QString mimeForFormat(const FORMATETC &) const override { return {}; }

private:
    static const PromisedFilesMimeData *virtualData(const QMimeData *mimeData)
    {
        const auto *data = qobject_cast<const PromisedFilesMimeData *>(mimeData);
        if (!data || data->entries.empty() || !data->hasFormat(PhotoDrag::virtualFilesMimeType))
            return nullptr;
        return data;
    }

    CLIPFORMAT m_descriptor;
    CLIPFORMAT m_contents;
};

} // namespace

void ensureRegistered()
{
    // QWindowsMimeConverter registers itself with the Windows platform plugin's MIME registry in its constructor, and
    // dereferences that plugin's native interface: under any other platform plugin (offscreen in the tests, minimal,
    // VNC) there is none and the constructor crashes. There are no Explorer drags there anyway.
    const QString platform = QGuiApplication::platformName();
    if (platform != QStringLiteral("windows") && platform != QStringLiteral("direct2d"))
        return;
    // Kept for the app's lifetime.
    static Converter *converter = new Converter;
    Q_UNUSED(converter);
}

} // namespace ncp::ui::ShellWinDrag
