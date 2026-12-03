// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Login.h"
#include "PhotosApi.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace ncp::net {

namespace Login {

std::optional<QUrl> normalizeServerAddress(const QString &input)
{
    QString text = input.trimmed();
    if (text.isEmpty())
        return std::nullopt;
    if (!text.startsWith(u"http://", Qt::CaseInsensitive) && !text.startsWith(u"https://", Qt::CaseInsensitive))
        text = u"https://"_s + text;
    const QUrl url(text, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty())
        return std::nullopt;
    return ServerConnection::normalized(url);
}

bool isUnencrypted(const QUrl &serverUrl)
{
    if (serverUrl.scheme().toLower() != u"http")
        return false;
    const auto host = serverUrl.host().toLower();
    return host != u"localhost" && host != u"127.0.0.1" && host != u"::1";
}

bool needsInsecureConsent(const QUrl &serverUrl)
{
    if (serverUrl.scheme().toLower() != u"http")
        return false;
#ifndef NDEBUG
    // Development servers on this machine (debug builds only).
    return isUnencrypted(serverUrl);
#else
    return true;
#endif
}

bool isAcceptableFlowUrl(const QUrl &url, const QUrl &serverUrl)
{
    if (!url.isValid() || url.host().isEmpty())
        return false;
    const auto scheme = url.scheme().toLower();
    return scheme == u"https" || (scheme == u"http" && serverUrl.scheme().toLower() == u"http");
}

static Request jsonRequest(const QByteArray &method, const QUrl &url)
{
    Request request;
    request.method = method;
    request.url = url;
    request.header("User-Agent", userAgent().toUtf8()).header("Accept", "application/json");
    request.timeoutMs = 30'000;
    return request;
}

static QUrl appending(const QUrl &base, const QString &path)
{
    QUrl url = base;
    QString p = url.path();
    while (p.endsWith(u'/'))
        p.chop(1);
    url.setPath(p + u'/' + path);
    return url;
}

ServerStatus status(const QUrl &serverUrl, const CancelTokenPtr &cancel)
{
    const auto response = HttpClient::forCurrentThread().send(jsonRequest("GET", appending(serverUrl, u"status.php"_s)), cancel);
    const auto notNextcloud = QCoreApplication::translate("Login", "No Nextcloud server was found at this address.");
    if (!response.isSuccess()) {
        if (response.status == 503)
            throw NetworkError(NetworkError::Kind::Maintenance);
        throw NetworkError(NetworkError::Kind::UnsupportedServer, notNextcloud);
    }
    const auto json = QJsonDocument::fromJson(response.data).object();
    if (json.isEmpty() || !json.contains(u"version"))
        throw NetworkError(NetworkError::Kind::UnsupportedServer, notNextcloud);
    ServerStatus status;
    status.installed = json.value(u"installed").toBool();
    status.maintenance = json.value(u"maintenance").toBool();
    status.version = json.value(u"version").toString();
    status.versionString = json.value(u"versionstring").toString();
    status.productName = json.value(u"productname").toString();
    if (status.maintenance)
        throw NetworkError(NetworkError::Kind::Maintenance);
    const auto version = ServerVersion::parse(status.version);
    if (!version || !version->isSupported())
        throw NetworkError(NetworkError::Kind::UnsupportedServer,
                           QCoreApplication::translate("Login", "This server is too old. Nextcloud %1 or later is required.")
                               .arg(ServerVersion::minimumSupportedMajor));
    return status;
}

QUrl keepingEncryption(const QUrl &url, const QUrl &typed)
{
    if (typed.scheme().toLower() != u"https" || url.scheme().toLower() != u"http")
        return url;
    QUrl secured = url;
    secured.setScheme(u"https"_s);
    if (secured.port() == 80)
        secured.setPort(-1);
    if (secured.port() == -1 && url.host().toLower() == typed.host().toLower())
        secured.setPort(typed.port());
    return secured;
}

Flow startFlow(const QUrl &serverUrl)
{
    const auto response = HttpClient::forCurrentThread().send(jsonRequest("POST", appending(serverUrl, u"index.php/login/v2"_s)));
    HttpClient::throwIfError(response);
    const auto json = QJsonDocument::fromJson(response.data).object();
    const auto poll = json.value(u"poll").toObject();
    const QUrl login(json.value(u"login").toString());
    const QUrl endpoint(poll.value(u"endpoint").toString());
    const auto token = poll.value(u"token").toString();
    if (!login.isValid() || !endpoint.isValid() || token.isEmpty())
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"login/v2"_s);
    Flow flow{keepingEncryption(login, serverUrl), keepingEncryption(endpoint, serverUrl), token};
    // The login page opens in the browser and the poll gets the app password: https only (http only when the server
    // itself is the http server the user accepted), never another scheme (file:, javascript:, a custom handler).
    if (!isAcceptableFlowUrl(flow.loginUrl, serverUrl) || !isAcceptableFlowUrl(flow.pollEndpoint, serverUrl))
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"login/v2"_s);
    return flow;
}

std::optional<Credentials> poll(const Flow &flow)
{
    auto request = jsonRequest("POST", flow.pollEndpoint);
    request.header("Content-Type", "application/x-www-form-urlencoded");
    request.body = OcsClient::formEncode({{u"token"_s, flow.token}});
    const auto response = HttpClient::forCurrentThread().send(request);
    if (response.status == 404)
        return std::nullopt;
    HttpClient::throwIfError(response);
    const auto json = QJsonDocument::fromJson(response.data).object();
    const QUrl server(json.value(u"server").toString());
    if (!server.isValid() || json.value(u"appPassword").toString().isEmpty())
        throw NetworkError(NetworkError::Kind::InvalidResponse, u"login/v2/poll"_s);
    return Credentials{ServerConnection::normalized(server), json.value(u"loginName").toString(),
                       json.value(u"appPassword").toString()};
}

Credentials waitForGrant(const Flow &flow, const CancelTokenPtr &cancel)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 20 * 60 * 1000) {
        if (cancel && cancel->isCancelled())
            throw NetworkError(NetworkError::Kind::Cancelled);
        try {
            if (auto credentials = poll(flow))
                return *credentials;
        } catch (const NetworkError &error) {
            if (!error.isTransient())
                throw;
        }
        QEventLoop loop;
        QTimer::singleShot(1000, &loop, &QEventLoop::quit);
        loop.exec();
    }
    throw NetworkError(NetworkError::Kind::TimedOut);
}

std::optional<Credentials> parseLoginUrl(const QString &text, bool *onetime)
{
    QString string = text.trimmed();
    bool isOnetime = false;
    if (string.startsWith(u"nc://onetime-login/")) {
        string = u"nc://login/"_s + string.mid(19);
        isOnetime = true;
    }
    if (!string.startsWith(u"nc://login/"))
        return std::nullopt;
    QString server, user, password;
    for (const auto &part : string.mid(11).split(u'&')) {
        if (part.startsWith(u"server:"))
            server = part.mid(7);
        else if (part.startsWith(u"user:"))
            user = QUrl::fromPercentEncoding(part.mid(5).toUtf8());
        else if (part.startsWith(u"password:"))
            password = QUrl::fromPercentEncoding(part.mid(9).toUtf8());
    }
    const QUrl serverUrl(server);
    const auto scheme = serverUrl.scheme().toLower();
    if (!serverUrl.isValid() || server.isEmpty() || user.isEmpty() || password.isEmpty() || serverUrl.host().isEmpty() ||
        (scheme != u"https" && scheme != u"http"))
        return std::nullopt;
    if (onetime)
        *onetime = isOnetime;
    return Credentials{ServerConnection::normalized(serverUrl), user, password};
}

Credentials exchangeOnetimeToken(const Credentials &credentials)
{
    const ServerConnection connection(credentials.serverUrl, credentials.loginName, credentials.loginName,
                                      credentials.appPassword);
    const auto data = OcsClient(connection).request("GET", u"ocs/v2.php/core/getapppassword-onetime"_s);
    return {credentials.serverUrl, credentials.loginName, data.toObject().value(u"apppassword").toString()};
}

Profile profile(const ServerConnection &connection)
{
    const auto data = OcsClient(connection).request("GET", u"ocs/v2.php/cloud/user"_s).toObject();
    return {data.value(u"id").toString(), data.value(u"displayname").toString(), data.value(u"email").toString()};
}

void revokeAppPassword(const ServerConnection &connection)
{
    OcsClient(connection).raw("DELETE", u"ocs/v2.php/core/apppassword"_s);
}

static Response wipeRequest(const ServerConnection &connection, const QString &path)
{
    Request request;
    request.method = "POST";
    request.url = connection.url(path);
    request.header("User-Agent", userAgent().toUtf8())
        .header("Content-Type", "application/x-www-form-urlencoded")
        .header("Accept", "application/json");
    request.body = OcsClient::formEncode({{u"token"_s, connection.appPassword}});
    return HttpClient::forCurrentThread().send(request);
}

bool remoteWipeRequested(const ServerConnection &connection)
{
    const auto response = wipeRequest(connection, u"index.php/core/wipe/check"_s);
    if (!response.isSuccess())
        return false;
    return QJsonDocument::fromJson(response.data).object().value(u"wipe").toBool();
}

void confirmRemoteWipe(const ServerConnection &connection)
{
    wipeRequest(connection, u"index.php/core/wipe/success"_s);
}

} // namespace Login

namespace FeatureDetector {

static QJsonValue path(const QJsonValue &root, std::initializer_list<const char16_t *> keys)
{
    QJsonValue value = root;
    for (const auto *key : keys)
        value = value.toObject().value(QString::fromUtf16(key));
    return value;
}

QString fingerprint(const QJsonObject &capabilities)
{
    const auto version = path(capabilities, {u"version", u"string"}).toString();
    const auto photos = path(capabilities, {u"capabilities", u"photos"});
    if (!photos.isObject())
        return version;
    QStringList names;
    for (const auto &item : photos.toObject().value(u"features").toArray())
        names.append(item.toString());
    names.sort();
    return version + u"|photos "_s + photos.toObject().value(u"version").toString() + u'|' + names.join(u',');
}

QString currentFingerprint(const ServerConnection &connection)
{
    return fingerprint(OcsClient(connection).request("GET", u"ocs/v2.php/cloud/capabilities"_s).toObject());
}

bool isMissingApi(const NetworkError &error)
{
    switch (error.kind()) {
    case NetworkError::Kind::NotFound:
    case NetworkError::Kind::Conflict:
        return true;
    case NetworkError::Kind::Http:
        return error.status() == 400 || error.status() == 501;
    case NetworkError::Kind::Ocs:
        return error.status() == 404 || error.status() == 998;
    default:
        return false;
    }
}

std::optional<ServerFeatures> fallback(const NetworkError &error, const ServerFeatures &cached)
{
    switch (error.kind()) {
    case NetworkError::Kind::Offline:
    case NetworkError::Kind::TimedOut:
    case NetworkError::Kind::Cancelled:
    case NetworkError::Kind::Transport:
    case NetworkError::Kind::Unauthorized:
    case NetworkError::Kind::UntrustedCertificate:
    case NetworkError::Kind::ClientCertificateRequired:
    case NetworkError::Kind::Maintenance:
    case NetworkError::Kind::RateLimited:
        return std::nullopt;
    default:
        return cached.coreOnly();
    }
}

static void applyCoreCapabilities(const QJsonValue &caps, ServerFeatures &features)
{
    if (path(caps, {u"files", u"undelete"}).toBool())
        features.enabled.insert(ServerFeature::Trashbin);
    if (caps.toObject().contains(u"notifications"))
        features.enabled.insert(ServerFeature::Notifications);
    if (path(caps, {u"files", u"comments"}).toBool() || caps.toObject().contains(u"comments"))
        features.enabled.insert(ServerFeature::Comments);
    if (path(caps, {u"files_sharing", u"public", u"enabled"}).toBool())
        features.enabled.insert(ServerFeature::PublicLinks);
    if (caps.toObject().contains(u"notify_push"))
        features.enabled.insert(ServerFeature::NotifyPush);
    const int parallel = path(caps, {u"files", u"chunked_upload", u"max_parallel_count"}).toInt();
    if (parallel > 0)
        features.maxParallelChunkUploads = parallel;
    const auto color = path(caps, {u"theming", u"color"}).toString();
    if (!color.isEmpty())
        features.themingColor = color;
}

static QStringList strings(const QJsonValue &value)
{
    QStringList list;
    for (const auto &item : value.toArray()) {
        if (item.isString())
            list.append(item.toString());
    }
    return list;
}

void applyPhotosCapability(const QJsonObject &photos, ServerFeatures &features)
{
    features.enabled.insert(ServerFeature::PhotosCapability);
    features.enabled.insert(ServerFeature::PhotosDAV);
    features.photosAppVersion = photos.value(u"version").toString();
    static const QHash<QString, ServerFeature> map{
        {u"config-api"_s, ServerFeature::ConfigAPI},
        {u"timeline-days"_s, ServerFeature::TimelineDays},
        {u"album-cover"_s, ServerFeature::AlbumCover},
        {u"album-description"_s, ServerFeature::AlbumDescription},
        {u"album-comments"_s, ServerFeature::AlbumComments},
        {u"album-sort-lastmodified"_s, ServerFeature::AlbumLastModified},
        {u"album-filter-tags"_s, ServerFeature::AlbumFilterTags},
        {u"album-change-tag"_s, ServerFeature::AlbumChangeTag},
        {u"place-country"_s, ServerFeature::PlaceCountry},
        {u"metadata-edit"_s, ServerFeature::MetadataEdit},
        {u"on-this-day-notifications"_s, ServerFeature::OnThisDayNotifications},
        {u"unified-search"_s, ServerFeature::UnifiedSearchPhotos},
        {u"folder-previews"_s, ServerFeature::FolderPreviews},
        {u"sync-feed"_s, ServerFeature::SyncFeed},
        {u"content-hash"_s, ServerFeature::ContentHash},
        {u"recognize-key"_s, ServerFeature::RecognizeKeyAPI},
        {u"video-renditions"_s, ServerFeature::VideoRenditions},
        {u"media-duration"_s, ServerFeature::MediaDuration},
    };
    for (const auto &name : strings(photos.value(u"features"))) {
        if (map.contains(name))
            features.enabled.insert(map.value(name));
    }
    const auto images = strings(path(photos, {u"mimetypes", u"image"}));
    if (!images.isEmpty())
        features.imageMimeTypes = images;
    const auto videos = strings(path(photos, {u"mimetypes", u"video"}));
    if (!videos.isEmpty())
        features.videoMimeTypes = videos;
    const auto places = path(photos, {u"places", u"enabled"});
    if (!(places.isBool() && !places.toBool()))
        features.enabled.insert(ServerFeature::Places);
    if (path(photos, {u"captions", u"enabled"}).toBool())
        features.enabled.insert(ServerFeature::Captions);
    if (path(photos, {u"captions", u"searchable"}).toBool())
        features.enabled.insert(ServerFeature::CaptionsSearchable);
    if (path(photos, {u"videoRenditions", u"enabled"}).toBool())
        features.enabled.insert(ServerFeature::VideoRenditions);
    if (path(photos, {u"apps", u"recognize"}).toBool())
        features.enabled.insert(ServerFeature::Recognize);
    if (path(photos, {u"apps", u"systemtags"}).toBool())
        features.enabled.insert(ServerFeature::Systemtags);
}

static QString rawValue(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    if (value.isBool())
        return value.toBool() ? u"true"_s : u"false"_s;
    if (value.isArray())
        return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    if (value.isObject())
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    if (value.isDouble())
        return dav::number(value.toDouble());
    return {};
}

void applyInitialState(const QHash<QString, QJsonValue> &state, ServerFeatures &features)
{
    features.enabled.insert(ServerFeature::PhotosDAV);
    const auto images = strings(state.value(u"image-mimes"_s));
    if (!images.isEmpty())
        features.imageMimeTypes = images;
    const auto videos = strings(state.value(u"video-mimes"_s));
    if (!videos.isEmpty())
        features.videoMimeTypes = videos;
    for (const auto &key : PhotosUserConfig::keys()) {
        if (state.contains(key))
            features.userConfig.apply(key, rawValue(state.value(key)));
    }
    if (state.contains(u"nomedia-paths"_s))
        features.nomediaPaths = strings(state.value(u"nomedia-paths"_s));
    if (state.value(u"recognize"_s).toBool())
        features.enabled.insert(ServerFeature::Recognize);
    if (state.value(u"systemtags"_s).toBool())
        features.enabled.insert(ServerFeature::Systemtags);
    const auto key = state.value(u"recognizeApiKey"_s).toString();
    if (!key.isEmpty())
        features.recognizeApiKey = key;
    if (state.value(u"trashbin"_s).toBool())
        features.enabled.insert(ServerFeature::Trashbin);
    if (state.value(u"caption-search"_s).toBool()) {
        features.enabled.insert(ServerFeature::Captions);
        features.enabled.insert(ServerFeature::CaptionsSearchable);
    }
    if (state.value(u"video-renditions"_s).toBool())
        features.enabled.insert(ServerFeature::VideoRenditions);
    if (state.contains(u"smartAlbums"_s))
        features.enabled.insert(ServerFeature::ConfigAPI);
    if (state.contains(u"onThisDayNotifications"_s))
        features.enabled.insert(ServerFeature::OnThisDayNotifications);
}

template<typename F>
static bool succeeds(F &&f)
{
    try {
        f();
        return true;
    } catch (const NetworkError &) {
        return false;
    }
}

static void probe(const ServerConnection &connection, const CancelTokenPtr &cancel, ServerFeatures &features,
                  bool skipPhotosProbes)
{
    const DavClient dav(connection, cancel);
    const OcsClient ocs(connection, cancel);
    const auto uid = connection.userId;
    const QList<dav::QName> resourceType{dav::prop::resourceType};
    if (!skipPhotosProbes) {
        if (succeeds([&] { dav.propfind(connection.davUrl(u"photos/"_s + uid + u'/'), 0, resourceType); }))
            features.enabled.insert(ServerFeature::PhotosDAV);
        if (features.has(ServerFeature::PhotosDAV)) {
            if (succeeds([&] { dav.propfind(connection.davUrl(u"photos/"_s + uid + u"/places/"_s), 0, resourceType); }))
                features.enabled.insert(ServerFeature::Places);
            std::optional<dav::Resource> sample;
            for (const auto &home : {u"albums"_s, u"sharedalbums"_s}) {
                if (sample)
                    break;
                try {
                    const auto resources = dav.propfind(
                        connection.davUrl(u"photos/"_s + uid + u'/' + home + u'/'), 1,
                        {dav::prop::cover, dav::prop::albumDescription, dav::prop::albumId, dav::prop::lastModified});
                    if (resources.size() > 1)
                        sample = resources[1];
                } catch (const NetworkError &) {
                }
            }
            if (sample) {
                if (sample->properties.contains(dav::prop::cover))
                    features.enabled.insert(ServerFeature::AlbumCover);
                if (sample->properties.contains(dav::prop::albumDescription))
                    features.enabled.insert(ServerFeature::AlbumDescription);
                if (sample->properties.contains(dav::prop::albumId))
                    features.enabled.insert(ServerFeature::AlbumComments);
                if (const auto modified = sample->httpDate(dav::prop::lastModified); modified && *modified > 0)
                    features.enabled.insert(ServerFeature::AlbumLastModified);
            }
            if (features.has(ServerFeature::Places)) {
                try {
                    const auto places =
                        dav.propfind(connection.davUrl(u"photos/"_s + uid + u"/places/"_s), 1, {dav::prop::placeCountry});
                    for (size_t i = 1; i < places.size(); ++i) {
                        if (places[i].properties.contains(dav::prop::placeCountry)) {
                            features.enabled.insert(ServerFeature::PlaceCountry);
                            break;
                        }
                    }
                } catch (const NetworkError &) {
                }
            }
        }
        QUrlQuery query;
        query.addQueryItem(u"mediaType"_s, u"all"_s);
        try {
            if (ocs.raw("GET", u"ocs/v2.php/apps/photos/api/v1/timeline/days"_s, query).isSuccess())
                features.enabled.insert(ServerFeature::TimelineDays);
        } catch (const NetworkError &) {
        }
    }
    if (!features.has(ServerFeature::Systemtags) &&
        succeeds([&] { dav.propfind(connection.davUrl(u"systemtags/"_s), 0, resourceType); }))
        features.enabled.insert(ServerFeature::Systemtags);
    if (!features.has(ServerFeature::Recognize)) {
        try {
            dav.propfind(connection.davUrl(u"recognize/"_s + uid + u'/'), 0, resourceType);
            features.enabled.insert(ServerFeature::Recognize);
        } catch (const NetworkError &error) {
            if (error.kind() == NetworkError::Kind::Forbidden)
                features.enabled.insert(ServerFeature::Recognize); // present, key required
        }
    }
    try {
        const auto types = ocs.request("GET", u"ocs/v2.php/taskprocessing/tasktypes"_s).toObject().value(u"types").toObject();
        if (types.contains(u"core:text2text"))
            features.enabled.insert(ServerFeature::TaskText2Text);
        if (types.contains(u"core:image2text:ocr"))
            features.enabled.insert(ServerFeature::TaskOCR);
        if (types.contains(u"core:analyze-images"))
            features.enabled.insert(ServerFeature::TaskAnalyzeImages);
    } catch (const NetworkError &) {
    }
    if (!skipPhotosProbes) {
        try {
            for (const auto &provider : ocs.request("GET", u"ocs/v2.php/search/providers"_s).toArray()) {
                if (provider.toObject().value(u"id").toString() == u"photos_albums") {
                    features.enabled.insert(ServerFeature::UnifiedSearchPhotos);
                    break;
                }
            }
        } catch (const NetworkError &) {
        }
    }
}

ServerFeatures detect(const ServerConnection &connection, const std::optional<ServerFeatures> &cached,
                      const CancelTokenPtr &cancel)
{
    const OcsClient ocs(connection, cancel);
    // 1. Capabilities
    const auto capabilities = ocs.request("GET", u"ocs/v2.php/cloud/capabilities"_s).toObject();
    ServerFeatures features;
    features.serverVersion = ServerVersion::parse(path(capabilities, {u"version", u"string"}).toString())
                                 .value_or(ServerVersion{path(capabilities, {u"version", u"major"}).toInt(),
                                                         path(capabilities, {u"version", u"minor"}).toInt(), 0});
    features.fingerprint = fingerprint(capabilities);
    const auto caps = capabilities.value(u"capabilities");
    applyCoreCapabilities(caps, features);
    const auto photosCapability = caps.toObject().value(u"photos");
    const bool hasPhotosCapability = photosCapability.isObject();
    if (hasPhotosCapability)
        applyPhotosCapability(photosCapability.toObject(), features);

    // 2. Photos bootstrap: config API, else initial-state scrape, else defaults or what the last detection found.
    enum class Bootstrap { ConfigApi, Scraped, Absent, Failed } bootstrap = Bootstrap::Absent;
    if (features.has(ServerFeature::ConfigAPI)) {
        try {
            const auto config = ocs.request("GET", u"ocs/v2.php/apps/photos/api/v1/config"_s).toObject();
            for (auto it = config.begin(); it != config.end(); ++it)
                features.userConfig.apply(it.key(), rawValue(it.value()));
            bootstrap = Bootstrap::ConfigApi;
        } catch (const NetworkError &error) {
            bootstrap = isMissingApi(error) ? Bootstrap::Absent : Bootstrap::Failed;
        }
    }
    if (bootstrap != Bootstrap::ConfigApi) {
        try {
            const auto state = InitialStateScraper::fetch(connection, cancel);
            applyInitialState(state, features);
            // A page without any Photos state is not the Photos page.
            bootstrap = state.isEmpty() ? Bootstrap::Failed : Bootstrap::Scraped;
        } catch (const NetworkError &error) {
            if (!isMissingApi(error))
                bootstrap = Bootstrap::Failed;
        }
    }
    if (bootstrap == Bootstrap::Failed && cached) {
        features.userConfig = cached->userConfig;
        if (!features.has(ServerFeature::PhotosCapability)) {
            features.imageMimeTypes = cached->imageMimeTypes;
            features.videoMimeTypes = cached->videoMimeTypes;
        }
    }
    if (bootstrap != Bootstrap::Scraped) {
        try {
            features.nomediaPaths = PhotosApi(connection, cancel).nomediaFolders();
        } catch (const NetworkError &error) {
            features.nomediaPaths = error.kind() == NetworkError::Kind::NotFound
                                        ? QStringList()
                                        : (cached ? cached->nomediaPaths : QStringList());
        }
    }
    // 3. Probes for what is still unknown.
    probe(connection, cancel, features, hasPhotosCapability);
    if (features.serverVersion.major >= 35)
        features.enabled.insert(ServerFeature::MetadataEdit);
    features.detectedAt = double(QDateTime::currentSecsSinceEpoch());
    return features;
}

} // namespace FeatureDetector

} // namespace ncp::net
