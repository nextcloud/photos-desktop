// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Policy.h"

#include "net/Client.h"
#include "net/Login.h"

#include <QFile>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSettings>

#include <algorithm>

Q_LOGGING_CATEGORY(lcPolicy, "ncp.policy")

using namespace Qt::StringLiterals;

namespace ncp::core {

static bool flag(const QVariant &value)
{
    if (value.typeId() == QMetaType::Bool)
        return value.toBool();
    const QString text = value.toString().trimmed().toLower();
    return text == u"1" || text == u"true" || text == u"yes" || text == u"on";
}

bool Policy::isEmpty() const
{
    return serverUrl.isEmpty() && username.isEmpty() && !disableMultiaccount && !enforcePasscodeLock && !disableLog &&
           !disableBackup && mapTileUrl.isEmpty() && updateUrl.isEmpty() && !disableUpdateCheck; // packaging: updates
}

static QString comparable(const QUrl &url)
{
    QUrl normalized = net::ServerConnection::normalized(url);
    QString path = normalized.path();
    while (path.endsWith(u'/'))
        path.chop(1);
    if (path.endsWith(u"/index.php"))
        path.chop(10);
    // The scheme counts: a policy for https://corp does not allow http://corp.
    const QString scheme = normalized.scheme().toLower();
    return scheme + u"://"_s + normalized.host().toLower() + u':' +
           QString::number(normalized.port(scheme == u"http" ? 80 : 443)) + path.toLower();
}

bool Policy::allowsServer(const QUrl &server) const
{
    if (serverUrl.isEmpty())
        return true;
    const auto fixed = net::Login::normalizeServerAddress(serverUrl);
    return fixed && comparable(*fixed) == comparable(server);
}

QVariantMap Policy::toMap() const
{
    return {{u"serverUrl"_s, serverUrl},
            {u"username"_s, username},
            {u"disableMultiaccount"_s, disableMultiaccount},
            {u"enforcePasscodeLock"_s, enforcePasscodeLock},
            {u"disableLog"_s, disableLog},
            {u"disableBackup"_s, disableBackup},
            {u"mapTileUrl"_s, mapTileUrl},
            {u"updateUrl"_s, updateUrl}, // packaging: updates
            {u"disableUpdateCheck"_s, disableUpdateCheck},
            {u"managed"_s, !isEmpty()}};
}

Policy Policy::fromMap(const QVariantMap &values)
{
    Policy policy;
    policy.serverUrl = values.value(u"serverUrl"_s).toString().trimmed();
    policy.username = values.value(u"username"_s).toString().trimmed();
    policy.disableMultiaccount = flag(values.value(u"disable_multiaccount"_s));
    policy.enforcePasscodeLock = flag(values.value(u"enforce_passcode_lock"_s));
    policy.disableLog = flag(values.value(u"disable_log"_s));
    policy.disableBackup = flag(values.value(u"disable_backup"_s));
    policy.mapTileUrl = values.value(u"map_tile_url"_s).toString().trimmed();
    // packaging: updates (SPEC §8.10)
    policy.updateUrl = values.value(u"update_url"_s).toString().trimmed();
    policy.disableUpdateCheck = flag(values.value(u"disable_update_check"_s));
    return policy;
}

static std::optional<Policy> fromFile(const QString &path)
{
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly))
        return std::nullopt;
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (!document.isObject()) {
        qCWarning(lcPolicy) << "policy file is not a JSON object:" << error.errorString();
        return std::nullopt;
    }
    return Policy::fromJson(document.object());
}

Policy Policy::load()
{
#if !defined(NDEBUG) || defined(NCP_TEST_OVERRIDES)
    // Debug and test builds only: in a release build an environment variable must not replace the organisation's
    // policy.
    const QString overridePath = qEnvironmentVariable("NCP_POLICY_FILE");
    if (!overridePath.isEmpty())
        return fromFile(overridePath).value_or(Policy());
#endif
#ifdef Q_OS_WIN
    // Machine policy first (GPO/Intune), then the user's (HKCU) for values the machine does not set.
    // win-verify: registry value names are case-insensitive (an administrator may write "ServerUrl" or
    // "Disable_Backup"), so they are matched to the policy's keys without regard to case.
    static const QStringList known{u"serverUrl"_s,           u"username"_s,    u"disable_multiaccount"_s,
                                   u"enforce_passcode_lock"_s, u"disable_log"_s, u"disable_backup"_s,
                                   u"map_tile_url"_s,        u"update_url"_s,  u"disable_update_check"_s};
    QVariantMap values;
    for (const auto *root : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"}) {
        QSettings settings(QString::fromLatin1(root) + u"\\Software\\Policies\\Nextcloud GmbH\\Nextcloud Photos"_s,
                           QSettings::NativeFormat);
        for (const auto &key : settings.childKeys()) {
            const auto match = std::find_if(known.begin(), known.end(),
                                            [&key](const QString &name) { return name.compare(key, Qt::CaseInsensitive) == 0; });
            values.insert(match != known.end() ? *match : key, settings.value(key));
        }
    }
    return fromMap(values);
#else
    return fromFile(u"/etc/nextcloud-photos/policy.json"_s).value_or(Policy());
#endif
}

} // namespace ncp::core
