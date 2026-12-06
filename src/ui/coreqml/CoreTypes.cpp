// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CoreTypes.h"

namespace ncp::ui {

namespace {

CoreObjects s_objects;

/// The object stays with main.cpp: the engine must not delete it.
template <typename T> T *shared(T *object)
{
    if (object)
        QJSEngine::setObjectOwnership(object, QJSEngine::CppOwnership);
    return object;
}

} // namespace

void setCoreObjects(const CoreObjects &objects)
{
    s_objects = objects;
}

core::AppModel *CoreAppForeign::create(QQmlEngine *, QJSEngine *)
{
    return shared(s_objects.app);
}

core::Uploads *CoreUploadsForeign::create(QQmlEngine *, QJSEngine *)
{
    return shared(s_objects.uploads);
}

core::CaptureUploadRouter *CoreUploadRouterForeign::create(QQmlEngine *, QJSEngine *)
{
    return shared(s_objects.uploadRouter);
}

core::ShellIntegration *CoreShellIntegrationForeign::create(QQmlEngine *, QJSEngine *)
{
    return shared(s_objects.shellIntegration);
}

core::BackupModel *CoreBackupForeign::create(QQmlEngine *, QJSEngine *)
{
    return shared(s_objects.backup);
}

core::Updates *CoreUpdatesForeign::create(QQmlEngine *, QJSEngine *)
{
    return shared(s_objects.updates);
}

} // namespace ncp::ui
