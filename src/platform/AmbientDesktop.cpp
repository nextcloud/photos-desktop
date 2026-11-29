// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Per-OS parts of AmbientDesktop.h. The Mac's are in macos/AmbientDesktopMac.mm. The Windows part cannot be compiled on
// the development Mac: it is kept small and is unverified until a Windows build (CI) and a run on a PC.

#include "AmbientDesktop.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QSettings>
#include <QThread>

#include <optional>

#ifdef NCP_HAVE_LINUX_DBUS
#include "linux/AmbientPortal.h"
#endif

#ifdef Q_OS_WIN
#include <windows.h>

#include <appmodel.h>
#include <shobjidl.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.System.UserProfile.h>
#endif

using namespace Qt::StringLiterals;

namespace ncp::platform {

#ifdef Q_OS_MACOS
// macos/AmbientDesktopMac.mm
namespace AmbientMac {
bool setDesktopPicture(const QString &file, QString *error);
bool reduceMotion();
quint32 holdDisplay(const QString &reason);
void releaseDisplay(quint32 assertion);
} // namespace AmbientMac
#endif

namespace AmbientDesktop {

namespace {

template<typename Callback>
void deliver(QObject *context, Callback callback)
{
    QMetaObject::invokeMethod(context, std::move(callback), Qt::QueuedConnection);
}

[[maybe_unused]] void onWorker(std::function<void()> body)
{
    QThread *thread = QThread::create(std::move(body));
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

#ifdef Q_OS_WIN
/// Every monitor, "Fill". Runs on a worker thread (COM is initialised there).
bool setWindowsDesktop(const QString &file, QString *error)
{
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IDesktopWallpaper *wallpaper = nullptr;
    HRESULT result = CoCreateInstance(__uuidof(DesktopWallpaper), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&wallpaper));
    if (SUCCEEDED(result) && wallpaper) {
        wallpaper->SetPosition(DWPOS_FILL);
        const std::wstring path = QDir::toNativeSeparators(file).toStdWString();
        result = wallpaper->SetWallpaper(nullptr, path.c_str());
        wallpaper->Release();
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    if (FAILED(result)) {
        *error = QCoreApplication::translate("AmbientDesktop", "Windows did not accept the desktop picture (error 0x%1).")
                     .arg(quint32(result), 8, 16, QChar(u'0'));
        return false;
    }
    return true;
}

/// Windows refuses this to apps without package identity (the MSI build): then the lock screen is left alone.
bool setWindowsLockScreen(const QString &file, QString *error)
{
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        const auto path = QDir::toNativeSeparators(file).toStdWString();
        const auto storageFile = winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(winrt::hstring(path)).get();
        winrt::Windows::System::UserProfile::LockScreen::SetImageFileAsync(storageFile).get();
        return true;
    } catch (const winrt::hresult_error &) {
        *error = QCoreApplication::translate("AmbientDesktop", "Windows lets only Store installations change the lock screen.");
    } catch (...) {
        *error = QCoreApplication::translate("AmbientDesktop", "The lock screen picture could not be changed.");
    }
    return false;
}
#endif

} // namespace

Support support()
{
    Support result;
#if defined(Q_OS_MACOS)
    result.desktop = true;
    result.note = QCoreApplication::translate("AmbientDesktop", "macOS does not let apps change the lock screen; the desktop picture is changed.");
#elif defined(Q_OS_WIN)
    result.desktop = true;
    // win-verify: only with package identity (the MSIX); the MSI and portable builds would only be refused.
    UINT32 length = 0;
    result.lockScreen = GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
    if (!result.lockScreen)
        result.note = QCoreApplication::translate("AmbientDesktop", "Windows lets only Store installations change the lock screen; other installations change the desktop.");
#elif defined(NCP_HAVE_LINUX_DBUS)
    result.desktop = true;
    result.lockScreen = true;
    result.note = QCoreApplication::translate("AmbientDesktop", "Your desktop may ask you to confirm the new picture.");
#else
    result.note = QCoreApplication::translate("AmbientDesktop", "Changing the wallpaper is not available on this system.");
#endif
    return result;
}

void setPicture(const QString &file, int targets, QObject *context, std::function<void(bool, const QString &)> done)
{
    QPointer<QObject> guard(context);
    if (qEnvironmentVariableIntValue("NCP_WALLPAPER_DRY_RUN") == 1) {
        deliver(context, [guard, done] {
            if (guard)
                done(true, QString());
        });
        return;
    }
#if defined(Q_OS_MACOS)
    Q_UNUSED(targets)
    QString error;
    const bool ok = AmbientMac::setDesktopPicture(file, &error);
    deliver(context, [guard, done, ok, error] {
        if (guard)
            done(ok, error);
    });
#elif defined(Q_OS_WIN)
    onWorker([guard, done, file, targets] {
        QString error;
        bool ok = true;
        if (targets & Desktop)
            ok = setWindowsDesktop(file, &error);
        if (ok && (targets & LockScreen)) {
            QString lockError;
            // Desktop only when Windows refuses the lock screen: not an error if the desktop was asked for too.
            if (!setWindowsLockScreen(file, &lockError) && !(targets & Desktop)) {
                ok = false;
                error = lockError;
            }
        }
        if (guard)
            deliver(guard.data(), [guard, done, ok, error] {
                if (guard)
                    done(ok, error);
            });
    });
#elif defined(NCP_HAVE_LINUX_DBUS)
    const QString setOn = targets == Both ? u"both"_s : targets == LockScreen ? u"lockscreen"_s : u"background"_s;
    AmbientPortal::setWallpaper(file, setOn, context, std::move(done));
#else
    Q_UNUSED(file)
    Q_UNUSED(targets)
    deliver(context, [guard, done] {
        if (guard)
            done(false, QCoreApplication::translate("AmbientDesktop", "Changing the wallpaper is not available on this system."));
    });
#endif
}

bool reduceMotion()
{
    static const bool value = [] {
        const QByteArray forced = qgetenv("NCP_REDUCE_MOTION");
        if (!forced.isEmpty())
            return forced == "1";
#if defined(Q_OS_MACOS)
        return AmbientMac::reduceMotion();
#elif defined(Q_OS_WIN)
        BOOL animations = TRUE;
        if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0))
            return animations == FALSE;
        return false;
#else
        // Plasma: an animation speed of 0 ("Instant").
        const QString kdeglobals = QDir::homePath() + u"/.config/kdeglobals"_s;
        if (qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains(u"KDE"_s) && QFile::exists(kdeglobals)) {
            QSettings settings(kdeglobals, QSettings::IniFormat);
            if (settings.contains(u"KDE/AnimationDurationFactor"_s))
                return settings.value(u"KDE/AnimationDurationFactor"_s).toDouble() == 0;
        }
#ifdef NCP_HAVE_LINUX_DBUS
        if (const auto enabled = AmbientPortal::animationsEnabled())
            return !*enabled;
#endif
        return false;
#endif
    }();
    return value;
}

} // namespace AmbientDesktop

FrameAwake::FrameAwake(const QString &reason)
{
#if defined(Q_OS_MACOS)
    m_macAssertion = AmbientMac::holdDisplay(reason);
    m_held = m_macAssertion != 0;
#elif defined(Q_OS_WIN)
    Q_UNUSED(reason)
    // Per thread: called and released on the GUI thread.
    m_held = SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED) != 0;
#elif defined(NCP_HAVE_LINUX_DBUS)
    m_held = AmbientPortal::inhibit(reason, &m_cookie, &m_portalHandle);
#else
    Q_UNUSED(reason)
#endif
}

FrameAwake::~FrameAwake()
{
#if defined(Q_OS_MACOS)
    if (m_macAssertion != 0)
        AmbientMac::releaseDisplay(m_macAssertion);
#elif defined(Q_OS_WIN)
    if (m_held)
        SetThreadExecutionState(ES_CONTINUOUS);
#elif defined(NCP_HAVE_LINUX_DBUS)
    if (m_held)
        AmbientPortal::uninhibit(m_cookie, m_portalHandle);
#endif
}

} // namespace ncp::platform
