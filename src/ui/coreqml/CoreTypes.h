// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The QML module Nextcloud.Photos.Core: the objects of `core` that QML uses as singletons (App, Uploads, UploadRouter,
// ShellIntegration, Backup, Updates) and the type of App.session. `core` does not link Qt QML, so its classes are
// registered here as foreign types. main.cpp creates the objects before the QML engine and hands them over with
// setCoreObjects(); the factories give QML those same objects (they stay owned by C++).

#pragma once

#include "core/AppModel.h"
#include "core/BackupModel.h"
#include "core/CaptureUploadRouter.h"
#include "core/OfflineFiles.h"
#include "core/Session.h"
#include "core/ShellIntegration.h"
#include "core/Updates.h"
#include "core/Uploads.h"

#include <QQmlEngine>

namespace ncp::ui {

/// The objects behind the singletons of Nextcloud.Photos.Core. They must outlive the QML engine.
struct CoreObjects
{
    core::AppModel *app = nullptr;
    core::Uploads *uploads = nullptr;
    core::CaptureUploadRouter *uploadRouter = nullptr;
    core::ShellIntegration *shellIntegration = nullptr;
    core::BackupModel *backup = nullptr;
    core::Updates *updates = nullptr;
};

/// Call before the first QML file is loaded.
void setCoreObjects(const CoreObjects &objects);

struct CoreAppForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::AppModel)
    QML_NAMED_ELEMENT(App)
    QML_SINGLETON

public:
    static ncp::core::AppModel *create(QQmlEngine *, QJSEngine *);
};

struct CoreSessionForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::Session)
    QML_NAMED_ELEMENT(Session)
    QML_UNCREATABLE("Provided by App")
};

struct CoreOfflineFilesForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::OfflineFiles)
    QML_ANONYMOUS
};

struct CoreUploadsForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::Uploads)
    QML_NAMED_ELEMENT(Uploads)
    QML_SINGLETON

public:
    static ncp::core::Uploads *create(QQmlEngine *, QJSEngine *);
};

struct CoreUploadRouterForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::CaptureUploadRouter)
    QML_NAMED_ELEMENT(UploadRouter)
    QML_SINGLETON

public:
    static ncp::core::CaptureUploadRouter *create(QQmlEngine *, QJSEngine *);
};

struct CoreShellIntegrationForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::ShellIntegration)
    QML_NAMED_ELEMENT(ShellIntegration)
    QML_SINGLETON

public:
    static ncp::core::ShellIntegration *create(QQmlEngine *, QJSEngine *);
};

struct CoreBackupForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::BackupModel)
    QML_NAMED_ELEMENT(Backup)
    QML_SINGLETON

public:
    static ncp::core::BackupModel *create(QQmlEngine *, QJSEngine *);
};

struct CoreUpdatesForeign
{
    Q_GADGET
    QML_FOREIGN(ncp::core::Updates)
    QML_NAMED_ELEMENT(Updates)
    QML_SINGLETON

public:
    static ncp::core::Updates *create(QQmlEngine *, QJSEngine *);
};

} // namespace ncp::ui
