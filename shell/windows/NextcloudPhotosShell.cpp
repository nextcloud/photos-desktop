// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: "Upload to Nextcloud Photos" in Explorer's context menu as an IExplorerCommand (SPEC-2026-11-27 §8.4). The
// MSIX declares it for photos, videos and folders (`desktop4:FileExplorerContextMenus` + a COM surrogate server in
// AppxManifest.xml.in), which puts it into Windows 11's first-level menu. Explorer hands the command the whole
// selection at once; the command starts `nextcloud-photos.exe --upload -- FILES…` from the DLL's own folder, and the
// running app shows its Upload dialog (account, folder, album). No Qt here: a plain COM in-process server.
//
// Unverified on a real Windows desktop (no Windows machine for development): compiled by the Windows CI build and
// packaged into the MSIX by the release workflow.

#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <new>
#include <string>
#include <vector>

#include "ShellCommandLine.h"

namespace {

// {8C397239-2F68-465C-8846-DD7AA9CBBE32} — the same in AppxManifest.xml.in.
constexpr CLSID uploadCommandClsid = {0x8c397239, 0x2f68, 0x465c, {0x88, 0x46, 0xdd, 0x7a, 0xa9, 0xcb, 0xbe, 0x32}};

HMODULE moduleHandle = nullptr;
LONG objectCount = 0;
LONG lockCount = 0;

std::wstring moduleFolder()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(moduleHandle, path.data(), DWORD(path.size()));
        if (length == 0)
            return {};
        if (length < path.size()) {
            path.resize(length);
            break;
        }
        path.resize(path.size() * 2);
    }
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1);
}

std::wstring appExecutable()
{
    return moduleFolder() + L"nextcloud-photos.exe";
}

/// The file-system paths of the selection (items without one, such as library entries, are left out).
std::vector<std::wstring> selectedPaths(IShellItemArray *items)
{
    std::vector<std::wstring> paths;
    DWORD count = 0;
    if (!items || FAILED(items->GetCount(&count)))
        return paths;
    for (DWORD i = 0; i < count; ++i) {
        IShellItem *item = nullptr;
        if (FAILED(items->GetItemAt(i, &item)) || !item)
            continue;
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
            paths.emplace_back(path);
            CoTaskMemFree(path);
        }
        item->Release();
    }
    return paths;
}

bool launch(const std::wstring &executable, std::wstring commandLine)
{
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // The app comes to the front with its Upload dialog.
    AllowSetForegroundWindow(ASFW_ANY);
    if (!CreateProcessW(executable.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

class UploadCommand final : public IExplorerCommand
{
public:
    UploadCommand() { InterlockedIncrement(&objectCount); }
    UploadCommand(const UploadCommand &) = delete;
    UploadCommand &operator=(const UploadCommand &) = delete;

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void **object) override
    {
        if (!object)
            return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IExplorerCommand))) {
            *object = static_cast<IExplorerCommand *>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ULONG(InterlockedIncrement(&m_references)); }
    IFACEMETHODIMP_(ULONG) Release() override
    {
        const LONG references = InterlockedDecrement(&m_references);
        if (references == 0)
            delete this;
        return ULONG(references);
    }

    // IExplorerCommand
    IFACEMETHODIMP GetTitle(IShellItemArray *, LPWSTR *name) override
    {
        return SHStrDupW(L"Upload to Nextcloud Photos", name);
    }
    IFACEMETHODIMP GetIcon(IShellItemArray *, LPWSTR *icon) override
    {
        return SHStrDupW((appExecutable() + L",0").c_str(), icon);
    }
    IFACEMETHODIMP GetToolTip(IShellItemArray *, LPWSTR *tip) override
    {
        if (tip)
            *tip = nullptr;
        return E_NOTIMPL;
    }
    IFACEMETHODIMP GetCanonicalName(GUID *guid) override
    {
        if (!guid)
            return E_POINTER;
        *guid = uploadCommandClsid;
        return S_OK;
    }
    IFACEMETHODIMP GetState(IShellItemArray *, BOOL, EXPCMDSTATE *state) override
    {
        if (!state)
            return E_POINTER;
        *state = ECS_ENABLED;
        return S_OK;
    }
    IFACEMETHODIMP Invoke(IShellItemArray *items, IBindCtx *) override
    {
        const auto paths = selectedPaths(items);
        if (paths.empty())
            return S_OK;
        const std::wstring executable = appExecutable();
        // `--` ends the options: a file name that starts with "-" stays a file.
        for (const auto &commandLine : ncp::shell::commandLines(executable, {L"--upload", L"--"}, paths)) {
            if (!launch(executable, commandLine))
                return HRESULT_FROM_WIN32(GetLastError());
        }
        return S_OK;
    }
    IFACEMETHODIMP GetFlags(EXPCMDFLAGS *flags) override
    {
        if (!flags)
            return E_POINTER;
        *flags = ECF_DEFAULT;
        return S_OK;
    }
    IFACEMETHODIMP EnumSubCommands(IEnumExplorerCommand **commands) override
    {
        if (commands)
            *commands = nullptr;
        return E_NOTIMPL;
    }

private:
    ~UploadCommand() { InterlockedDecrement(&objectCount); }
    LONG m_references = 1;
};

class Factory final : public IClassFactory
{
public:
    IFACEMETHODIMP QueryInterface(REFIID riid, void **object) override
    {
        if (!object)
            return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *object = static_cast<IClassFactory *>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    // One static factory for the module's lifetime.
    IFACEMETHODIMP_(ULONG) AddRef() override { return 2; }
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }

    IFACEMETHODIMP CreateInstance(IUnknown *outer, REFIID riid, void **object) override
    {
        if (!object)
            return E_POINTER;
        *object = nullptr;
        if (outer)
            return CLASS_E_NOAGGREGATION;
        auto *command = new (std::nothrow) UploadCommand;
        if (!command)
            return E_OUTOFMEMORY;
        const HRESULT hr = command->QueryInterface(riid, object);
        command->Release();
        return hr;
    }
    IFACEMETHODIMP LockServer(BOOL lock) override
    {
        if (lock)
            InterlockedIncrement(&lockCount);
        else
            InterlockedDecrement(&lockCount);
        return S_OK;
    }
};

Factory factory;

} // namespace

extern "C" BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        moduleHandle = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID *object)
{
    if (!object)
        return E_POINTER;
    *object = nullptr;
    if (!IsEqualCLSID(clsid, uploadCommandClsid))
        return CLASS_E_CLASSNOTAVAILABLE;
    return factory.QueryInterface(riid, object);
}

STDAPI DllCanUnloadNow()
{
    return objectCount == 0 && lockCount == 0 ? S_OK : S_FALSE;
}
