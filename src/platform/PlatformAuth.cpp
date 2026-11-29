// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Windows Hello and the fallback of the other platforms. The Mac's implementation is in macos/PlatformAuthMac.mm.
// The Windows part cannot be compiled on the development Mac: it is kept minimal. win-verify: on GitHub's Windows
// runners (tests/test_win_platform.cpp) Hello answers "not available" without hanging and the session-lock
// notification is registered; a PC with Windows Hello and a real Win+L are not tried.

#include "PlatformAuth.h"

#include <QCoreApplication>
#include <QPointer>
#include <QThread>

#include <vector>

#ifdef NCP_HAVE_LINUX_DBUS
#include "linux/LinuxScreenLock.h"
#endif

#ifdef Q_OS_WIN
#include <QGuiApplication>
#include <QWindow>

#include <windows.h>

#include <UserConsentVerifierInterop.h>
#include <wtsapi32.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Security.Credentials.UI.h>
#endif

namespace ncp::platform {

namespace {

/// Runs `body` on a thread of its own (WinRT's blocking `get()` is not allowed on the GUI thread).
[[maybe_unused]] void onWorker(std::function<void()> body)
{
    QThread *thread = QThread::create(std::move(body));
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

template<typename Callback>
void deliver(QObject *context, Callback callback)
{
    QMetaObject::invokeMethod(context, std::move(callback), Qt::QueuedConnection);
}

} // namespace

#ifndef Q_OS_MACOS

#ifdef Q_OS_WIN

using winrt::Windows::Security::Credentials::UI::UserConsentVerificationResult;
using winrt::Windows::Security::Credentials::UI::UserConsentVerifier;
using winrt::Windows::Security::Credentials::UI::UserConsentVerifierAvailability;

void checkSystemAuthentication(QObject *context, std::function<void(bool)> done)
{
    QPointer<QObject> guard(context);
    onWorker([guard, done = std::move(done)] {
        bool available = false;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            available = UserConsentVerifier::CheckAvailabilityAsync().get() == UserConsentVerifierAvailability::Available;
        } catch (...) {
            available = false;
        }
        if (guard)
            deliver(guard.data(), [guard, done, available] {
                if (guard)
                    done(available);
            });
    });
}

QString systemAuthenticationName()
{
    return QCoreApplication::translate("PlatformAuth", "Windows Hello");
}

void authenticate(const QString &reason, QObject *context, std::function<void(bool, const QString &)> done)
{
    // The prompt belongs to the window in front, so that it comes up in front of it.
    QWindow *window = QGuiApplication::focusWindow();
    if (!window && !QGuiApplication::topLevelWindows().isEmpty())
        window = QGuiApplication::topLevelWindows().first();
    const HWND hwnd = window ? reinterpret_cast<HWND>(window->winId()) : nullptr;
    QPointer<QObject> guard(context);
    onWorker([guard, done = std::move(done), reason, hwnd] {
        bool granted = false;
        QString message;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            auto interop = winrt::get_activation_factory<UserConsentVerifier, IUserConsentVerifierInterop>();
            winrt::Windows::Foundation::IAsyncOperation<UserConsentVerificationResult> operation{nullptr};
            const winrt::hstring text(reinterpret_cast<const wchar_t *>(reason.utf16()), uint32_t(reason.size()));
            winrt::check_hresult(interop->RequestVerificationForWindowAsync(
                hwnd, static_cast<HSTRING>(winrt::get_abi(text)),
                winrt::guid_of<winrt::Windows::Foundation::IAsyncOperation<UserConsentVerificationResult>>(),
                winrt::put_abi(operation)));
            granted = operation.get() == UserConsentVerificationResult::Verified;
        } catch (const winrt::hresult_error &error) {
            message = QString::fromWCharArray(error.message().c_str());
        } catch (...) {
            message = QCoreApplication::translate("PlatformAuth", "Windows Hello is not available.");
        }
        if (guard)
            deliver(guard.data(), [guard, done, granted, message] {
                if (guard)
                    done(granted, message);
            });
    });
}

#else // Linux and others: nothing the app can use; the app PIN is used.

void checkSystemAuthentication(QObject *context, std::function<void(bool)> done)
{
    deliver(context, [done = std::move(done)] { done(false); });
}

QString systemAuthenticationName()
{
    return {};
}

void authenticate(const QString &, QObject *context, std::function<void(bool, const QString &)> done)
{
    deliver(context, [done = std::move(done)] {
        done(false, QCoreApplication::translate("PlatformAuth", "This system has no authentication the app can use."));
    });
}

#endif // Q_OS_WIN

#ifdef Q_OS_WIN
namespace {
// win-verify: the session's lock (Win+L, a locked or switched session) through WTSRegisterSessionNotification on a
// message-only window of the GUI thread, whose messages Qt's event dispatcher delivers.
struct ScreenLockWatch
{
    QPointer<QObject> context;
    std::function<void()> onLocked;
};

std::vector<ScreenLockWatch> &screenLockWatches()
{
    static std::vector<ScreenLockWatch> watches;
    return watches;
}

LRESULT CALLBACK screenLockProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_WTSSESSION_CHANGE) {
        if (wParam == WTS_SESSION_LOCK) {
            for (const auto &watch : screenLockWatches()) {
                if (watch.context)
                    QMetaObject::invokeMethod(watch.context.data(), watch.onLocked, Qt::QueuedConnection);
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

HWND screenLockWindow()
{
    static const HWND window = [] {
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = screenLockProcedure;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"NextcloudPhotosScreenLock";
        RegisterClassW(&windowClass);
        HWND hwnd = CreateWindowExW(0, windowClass.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                    windowClass.hInstance, nullptr);
        if (hwnd && !WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION)) {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        return hwnd;
    }();
    return window;
}
} // namespace
#endif

bool watchScreenLock(QObject *context, std::function<void()> onLocked)
{
#if defined(NCP_HAVE_LINUX_DBUS)
    return LinuxScreenLock::watch(context, std::move(onLocked));
#elif defined(Q_OS_WIN)
    if (!screenLockWindow())
        return false;
    screenLockWatches().push_back({context, std::move(onLocked)});
    return true;
#else
    Q_UNUSED(context)
    Q_UNUSED(onLocked)
    return false;
#endif
}

#endif // !Q_OS_MACOS

} // namespace ncp::platform
