// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Policies set by an organisation (SPEC §5.1.8; the role of MDM/AppConfig, Apple §5.1.9), with the keys of the
// Nextcloud Files app plus `disable_backup` and `map_tile_url`: on Windows from the registry
// (`HKLM\Software\Policies\Nextcloud GmbH\Nextcloud Photos`, deployable by GPO/Intune), on Linux (and the Mac
// development build) from `/etc/nextcloud-photos/policy.json`; `NCP_POLICY_FILE` names another JSON file (debug and test
// builds only).
// Ported from photos-apple: PhotosCore/ManagedConfiguration.swift.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QUrl>
#include <QVariantMap>

namespace ncp::core {

struct Policy
{
    /// The only server logins may go to (also from login links).
    QString serverUrl;
    /// Proposed on the login page.
    QString username;
    /// Logging in again to the existing account is allowed, a second one is not.
    bool disableMultiaccount = false;
    /// App lock on, its switch locked (for the app-lock feature).
    bool enforcePasscodeLock = false;
    /// No kept log and no diagnostics export.
    bool disableLog = false;
    /// Backup off (for the backup feature).
    bool disableBackup = false;
    /// Tiles of the map from this server (`{z}/{x}/{y}` template).
    QString mapTileUrl;
    /// packaging: the update feed (SPEC §8.10) and whether the app may look for updates at all.
    QString updateUrl;
    bool disableUpdateCheck = false;

    bool isEmpty() const;
    /// Whether a login to this server is allowed (same scheme-less host, port and path as `serverUrl`).
    bool allowsServer(const QUrl &server) const;
    QVariantMap toMap() const;

    /// From values as the registry or a JSON file hold them: booleans as true/false, 1/0 or "true"/"1".
    static Policy fromMap(const QVariantMap &values);
    static Policy fromJson(const QJsonObject &json) { return fromMap(json.toVariantMap()); }
    /// The policy of this computer (registry, policy file or `NCP_POLICY_FILE`).
    static Policy load();
};

} // namespace ncp::core
