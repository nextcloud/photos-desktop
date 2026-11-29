// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Windows part cannot be run on the development Mac or in CI (the share sheet needs a user session and the MSIX
// installed); it is compiled by the Windows CI build and unverified otherwise.

#include "ShellShareTarget.h"

#ifdef Q_OS_WIN
#include <QDir>
#include <QLoggingCategory>

#include <thread>

#include <windows.h>

#include <appmodel.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.ShareTarget.h>
#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>

Q_LOGGING_CATEGORY(lcShareTarget, "ncp.shell.sharetarget")
#endif

namespace ncp::platform::ShellShareTarget {

#ifdef Q_OS_WIN

namespace {

bool hasPackageIdentity()
{
    UINT32 length = 0;
    return GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
}

QString fromHString(const winrt::hstring &text)
{
    return QString::fromWCharArray(text.c_str(), qsizetype(text.size()));
}

QStringList readShare(const QString &copyFolder)
{
    using namespace winrt::Windows::ApplicationModel;
    using namespace winrt::Windows::ApplicationModel::Activation;
    using namespace winrt::Windows::ApplicationModel::DataTransfer;
    using namespace winrt::Windows::Storage;
    QStringList paths;
    const auto activation = AppInstance::GetActivatedEventArgs();
    if (!activation || activation.Kind() != ActivationKind::ShareTarget)
        return paths;
    const auto share = activation.as<ShareTargetActivatedEventArgs>().ShareOperation();
    share.ReportStarted();
    if (share.Data().Contains(StandardDataFormats::StorageItems())) {
        const auto items = share.Data().GetStorageItemsAsync().get();
        StorageFolder target{nullptr};
        for (const auto &item : items) {
            const QString path = fromHString(item.Path());
            if (!path.isEmpty()) {
                paths.append(QDir::fromNativeSeparators(path));
                continue;
            }
            // No file of its own (an app's virtual item): a copy in the cache.
            const auto file = item.try_as<StorageFile>();
            if (!file || copyFolder.isEmpty())
                continue;
            if (!target) {
                QDir().mkpath(copyFolder);
                target = StorageFolder::GetFolderFromPathAsync(winrt::hstring(QDir::toNativeSeparators(copyFolder).toStdWString())).get();
            }
            const auto copy = file.CopyAsync(target, file.Name(), NameCollisionOption::GenerateUniqueName).get();
            paths.append(QDir::fromNativeSeparators(fromHString(copy.Path())));
        }
    }
    share.ReportDataRetrieved();
    share.ReportCompleted();
    return paths;
}

} // namespace

QStringList takeSharedFiles(const QString &copyFolder)
{
    if (!hasPackageIdentity())
        return {};
    QStringList paths;
    // WinRT's blocking get() is not allowed on a single-threaded apartment: a thread of its own (multi-threaded).
    std::thread worker([&paths, copyFolder] {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            paths = readShare(copyFolder);
        } catch (const winrt::hresult_error &error) {
            qCWarning(lcShareTarget) << "share target:" << QString::fromWCharArray(error.message().c_str());
        }
        winrt::uninit_apartment();
    });
    worker.join();
    return paths;
}

#else

QStringList takeSharedFiles(const QString &copyFolder)
{
    Q_UNUSED(copyFolder);
    return {};
}

#endif

} // namespace ncp::platform::ShellShareTarget
