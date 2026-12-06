// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Secrets.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#ifdef NCP_HAVE_QTKEYCHAIN
#include <qt6keychain/keychain.h>
#endif

// A build without the development overrides is a release package: it keeps app passwords in the system keychain and
// never in the file store below. CMake refuses that configuration too (src/core/CMakeLists.txt).
#if !defined(NCP_HAVE_QTKEYCHAIN) && !defined(NCP_DEV_OVERRIDES)
#error "A build without NCP_DEV_OVERRIDES (a release package) needs QtKeychain: app passwords must not go to a file."
#endif

namespace ncp::core::Secrets {

static const QString service = QStringLiteral("Nextcloud Photos");

bool usesDevelopmentStore()
{
#ifndef NCP_DEV_OVERRIDES
    // A release package: never the file store (the #error above makes sure the keychain is there).
    return false;
#else
#ifndef NCP_HAVE_QTKEYCHAIN
    return true;
#else
    // Debug and test builds only: a release build never moves app passwords out of the keychain into a file.
    if (qEnvironmentVariableIsSet("NCP_DEV_SECRETS"))
        return qEnvironmentVariableIntValue("NCP_DEV_SECRETS") != 0;
#if defined(Q_OS_MACOS) && !defined(NDEBUG)
    return true;
#else
    return false;
#endif
#endif
#endif
}

static QString devPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/dev-secrets.json");
}

static QJsonObject devLoad()
{
    QFile file(devPath());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

static bool devSave(const QJsonObject &json, QString *error = nullptr)
{
    QDir().mkpath(QFileInfo(devPath()).absolutePath());
    QSaveFile file(devPath());
    // User-only before a secret is written: the temporary file becomes the file on commit.
    const bool ok = file.open(QIODevice::WriteOnly) &&
                    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
                    file.write(QJsonDocument(json).toJson()) >= 0 && file.commit();
    if (!ok) {
        if (error)
            *error = file.errorString();
        file.cancelWriting();
    }
    return ok;
}

bool write(const QString &key, const QString &secret, QString *error)
{
    if (usesDevelopmentStore()) {
        auto json = devLoad();
        json[key] = secret;
        return devSave(json, error);
    }
#ifdef NCP_HAVE_QTKEYCHAIN
    QKeychain::WritePasswordJob job(service);
    job.setAutoDelete(false);
    job.setKey(key);
    job.setTextData(secret);
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    if (job.error() != QKeychain::NoError) {
        if (error)
            *error = job.errorString();
        return false;
    }
    return true;
#else
    Q_UNUSED(error)
    return false;
#endif
}

std::optional<QString> read(const QString &key, QString *error)
{
    if (usesDevelopmentStore()) {
        const auto json = devLoad();
        if (!json.contains(key))
            return std::nullopt;
        return json.value(key).toString();
    }
#ifdef NCP_HAVE_QTKEYCHAIN
    QKeychain::ReadPasswordJob job(service);
    job.setAutoDelete(false);
    job.setKey(key);
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
    if (job.error() != QKeychain::NoError) {
        if (error)
            *error = job.errorString();
        return std::nullopt;
    }
    return job.textData();
#else
    Q_UNUSED(error)
    return std::nullopt;
#endif
}

void remove(const QString &key)
{
    if (usesDevelopmentStore()) {
        auto json = devLoad();
        json.remove(key);
        devSave(json);
        return;
    }
#ifdef NCP_HAVE_QTKEYCHAIN
    QKeychain::DeletePasswordJob job(service);
    job.setAutoDelete(false);
    job.setKey(key);
    QEventLoop loop;
    QObject::connect(&job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job.start();
    loop.exec();
#endif
}

} // namespace ncp::core::Secrets
