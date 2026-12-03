// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Login Flow v2, account profile, app-password revocation and remote wipe (SPEC §5.1), and feature detection
// (SPEC §5.3). Blocking; for worker threads. Ported from photos-apple: Login/LoginFlow.swift,
// Features/FeatureDetector.swift.

#pragma once

#include "Client.h"
#include "model/Model.h"

namespace ncp::net {

struct ServerStatus
{
    bool installed = false;
    bool maintenance = false;
    QString version;
    QString versionString;
    QString productName;
};

struct Credentials
{
    QUrl serverUrl;
    QString loginName;
    QString appPassword;
};

namespace Login {
/// Adds `https://`, trims, drops `/index.php`; nothing for an empty or invalid address.
std::optional<QUrl> normalizeServerAddress(const QString &input);
/// http to a host that is not this machine.
bool isUnencrypted(const QUrl &serverUrl);
/// Whether the user must accept an unencrypted connection before it is used: every http server (in debug builds not
/// one on this machine).
bool needsInsecureConsent(const QUrl &serverUrl);
/// A Login Flow URL from the server (login page, poll endpoint): https, or http when `serverUrl` is http.
bool isAcceptableFlowUrl(const QUrl &url, const QUrl &serverUrl);
/// `status.php`; throws for maintenance, not-a-Nextcloud and too-old servers.
ServerStatus status(const QUrl &serverUrl, const CancelTokenPtr &cancel = {});

struct Flow
{
    QUrl loginUrl;
    QUrl pollEndpoint;
    QString token;
};
Flow startFlow(const QUrl &serverUrl);
/// One poll; nothing while the user has not granted access yet.
std::optional<Credentials> poll(const Flow &flow);
/// Polls every second for up to 20 minutes.
Credentials waitForGrant(const Flow &flow, const CancelTokenPtr &cancel);
/// Keeps https when the user typed https and the server answered with http URLs.
QUrl keepingEncryption(const QUrl &url, const QUrl &typed);

/// `nc://login/server:…&user:…&password:…` (and `nc://onetime-login/…`).
std::optional<Credentials> parseLoginUrl(const QString &text, bool *onetime = nullptr);
Credentials exchangeOnetimeToken(const Credentials &credentials);

struct Profile
{
    QString id;
    QString displayName;
    QString email;
};
Profile profile(const ServerConnection &connection);
void revokeAppPassword(const ServerConnection &connection);
bool remoteWipeRequested(const ServerConnection &connection);
void confirmRemoteWipe(const ServerConnection &connection);
} // namespace Login

namespace FeatureDetector {
/// Builds the server's features: capabilities, Photos bootstrap (config API / initial state), probes.
ServerFeatures detect(const ServerConnection &connection, const std::optional<ServerFeatures> &cached = {},
                      const CancelTokenPtr &cancel = {});
/// A short string that changes when the server's version or Photos capability changes.
QString fingerprint(const QJsonObject &capabilities);
QString currentFingerprint(const ServerConnection &connection);
/// What remains usable after a detection failed with this error; nothing when the cached value stays.
std::optional<ServerFeatures> fallback(const NetworkError &error, const ServerFeatures &cached);
bool isMissingApi(const NetworkError &error);
void applyInitialState(const QHash<QString, QJsonValue> &state, ServerFeatures &features);
void applyPhotosCapability(const QJsonObject &photos, ServerFeatures &features);
} // namespace FeatureDetector

} // namespace ncp::net
