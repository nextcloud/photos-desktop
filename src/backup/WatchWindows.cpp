// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "WatchWindows.h"

#ifdef Q_OS_WIN

#include <QDir>
#include <QLoggingCategory>
#include <QPointer>
#include <QThread>

#include <algorithm>
#include <vector>

#include <windows.h>

Q_LOGGING_CATEGORY(lcWatchWindows, "ncp.watch.windows")

namespace ncp::backup {

/// Reads one tree's changes until stopped. Signals go to the GUI thread queued.
class WatchWindowsThread : public QThread
{
public:
    WatchWindowsThread(const QString &root, int bufferBytes, int readDelay, WatchWindows *owner)
        : m_root(root)
        , m_bufferBytes(std::max(bufferBytes, 256))
        , m_readDelay(readDelay)
        , m_owner(owner)
    {
        m_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    ~WatchWindowsThread() override
    {
        if (m_stop)
            SetEvent(m_stop);
        wait();
        if (m_stop)
            CloseHandle(m_stop);
    }

    bool open()
    {
        const std::wstring path = QDir::toNativeSeparators(m_root).toStdWString();
        if (!m_stop)
            return false;
        m_dir = CreateFileW(path.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (m_dir == INVALID_HANDLE_VALUE)
            return false;
        m_overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        // DWORD-aligned, at most 64 KB for network shares.
        m_storage.resize(size_t(m_bufferBytes + 3) / sizeof(DWORD));
        // win-verify: the first read is issued here, on the caller's thread, so that watch() returns with the tree
        // watched; changes made right after it were lost while the thread was still starting.
        if (!m_overlapped.hEvent || !read()) {
            if (m_overlapped.hEvent)
                CloseHandle(m_overlapped.hEvent);
            m_overlapped.hEvent = nullptr;
            CloseHandle(m_dir);
            m_dir = INVALID_HANDLE_VALUE;
            return false;
        }
        return true;
    }

protected:
    bool read()
    {
        constexpr DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE |
                                 FILE_NOTIFY_CHANGE_LAST_WRITE;
        ResetEvent(m_overlapped.hEvent);
        return ReadDirectoryChangesW(m_dir, m_storage.data(), DWORD(m_storage.size() * sizeof(DWORD)), TRUE, filter, nullptr,
                                     &m_overlapped, nullptr);
    }

    void run() override
    {
        auto &overlapped = m_overlapped;
        const auto *buffer = reinterpret_cast<const BYTE *>(m_storage.data());
        for (bool pending = true;; pending = false) {
            if (!pending && !read()) {
                qCWarning(lcWatchWindows) << "ReadDirectoryChangesW failed:" << GetLastError();
                notify(&WatchBackend::overflowed);
                break;
            }
            const HANDLE handles[2] = {overlapped.hEvent, m_stop};
            const DWORD which = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (which != WAIT_OBJECT_0) {
                CancelIoEx(m_dir, &overlapped);
                DWORD ignored = 0;
                GetOverlappedResult(m_dir, &overlapped, &ignored, TRUE);
                break;
            }
            DWORD bytes = 0;
            if (!GetOverlappedResult(m_dir, &overlapped, &bytes, FALSE)) {
                const DWORD error = GetLastError();
                if (error == ERROR_NOTIFY_ENUM_DIR) {
                    // win-verify: how an overflow is reported for overlapped reads (not 0 bytes): a full pass, and on.
                    notify(&WatchBackend::overflowed);
                    continue;
                }
                // The folder went away (drive unplugged) or access was lost: one more pass sorts it out.
                qCInfo(lcWatchWindows) << "stopped watching" << m_root << error;
                notify(&WatchBackend::overflowed);
                break;
            }
            if (bytes == 0) {
                // The buffer overflowed: the system dropped the events.
                notify(&WatchBackend::overflowed);
                continue;
            }
            bool relevant = false;
            for (DWORD offset = 0;;) {
                const auto *info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(buffer + offset);
                const QString name = QString::fromWCharArray(info->FileName, int(info->FileNameLength / sizeof(WCHAR)));
                if (WatchBackend::isRelevantName(name.section(u'\\', -1)))
                    relevant = true;
                if (info->NextEntryOffset == 0)
                    break;
                offset += info->NextEntryOffset;
            }
            if (relevant)
                notify(&WatchBackend::changed);
            if (m_readDelay > 0 && WaitForSingleObject(m_stop, DWORD(m_readDelay)) == WAIT_OBJECT_0)
                break;
        }
        CloseHandle(overlapped.hEvent);
        CloseHandle(m_dir);
        m_dir = INVALID_HANDLE_VALUE;
    }

private:
    void notify(void (WatchBackend::*signal)())
    {
        QPointer<WatchWindows> owner = m_owner;
        QMetaObject::invokeMethod(m_owner, [owner, signal] {
            if (owner)
                (owner.data()->*signal)();
        }, Qt::QueuedConnection);
    }

    QString m_root;
    OVERLAPPED m_overlapped{};
    std::vector<DWORD> m_storage;
    int m_bufferBytes;
    int m_readDelay;
    WatchWindows *m_owner;
    HANDLE m_dir = INVALID_HANDLE_VALUE;
    HANDLE m_stop = nullptr;
};

WatchWindows::WatchWindows(QObject *parent)
    : WatchBackend(parent)
{
}

WatchWindows::~WatchWindows()
{
    stop();
}

void WatchWindows::stop()
{
    m_threads.clear(); // each thread stops and closes its handle
}

bool WatchWindows::watch(const QStringList &roots, const QStringList &excludedRoots)
{
    Q_UNUSED(excludedRoots) // changes inside them only cause a pass that skips them
    stop();
    for (const auto &root : roots) {
        auto thread = std::make_unique<WatchWindowsThread>(root, m_bufferBytes, m_readDelay, this);
        if (!thread->open()) {
            qCInfo(lcWatchWindows) << "cannot watch" << root << GetLastError();
            continue; // an unplugged drive: the daily and periodic passes cover it
        }
        thread->start(QThread::LowPriority);
        m_threads.push_back(std::move(thread));
    }
    return true;
}

} // namespace ncp::backup

#endif
