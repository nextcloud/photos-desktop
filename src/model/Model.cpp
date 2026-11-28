// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Model.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUrl>

#include <array>
#include <cmath>

namespace ncp {

QString toString(MediaKind kind)
{
    return kind == MediaKind::Video ? QStringLiteral("video") : QStringLiteral("image");
}

std::optional<MediaKind> mediaKindFromString(const QString &value)
{
    if (value == u"image")
        return MediaKind::Image;
    if (value == u"video")
        return MediaKind::Video;
    return std::nullopt;
}

bool MediaItem::hasLocation() const
{
    if (!latitude || !longitude || !std::isfinite(*latitude) || !std::isfinite(*longitude))
        return false;
    return !(*latitude == 0 && *longitude == 0);
}

double MediaItem::aspectRatio() const
{
    if (!width || !height || *width <= 0 || *height <= 0)
        return 1;
    return double(*width) / double(*height);
}

QString MediaItem::directory() const
{
    const auto slash = path.lastIndexOf(u'/');
    if (slash <= 0)
        return QStringLiteral("/");
    return path.left(slash);
}

QString toString(AlbumKind kind)
{
    switch (kind) {
    case AlbumKind::Own:
        return QStringLiteral("own");
    case AlbumKind::Shared:
        return QStringLiteral("shared");
    case AlbumKind::PublicLink:
        return QStringLiteral("publicLink");
    }
    return QStringLiteral("own");
}

AlbumKind albumKindFromString(const QString &value)
{
    if (value == u"shared")
        return AlbumKind::Shared;
    if (value == u"publicLink")
        return AlbumKind::PublicLink;
    return AlbumKind::Own;
}

QString Album::titleWithoutOwnerSuffix(const QString &name, const QString &ownerId)
{
    if (!ownerId.isEmpty()) {
        const QString suffix = u" (" + ownerId + u')';
        if (name.endsWith(suffix))
            return name.left(name.size() - suffix.size());
    }
    static const QRegularExpression ownerSuffix(QStringLiteral(" \\([^()]+\\)$"));
    const auto match = ownerSuffix.match(name);
    if (match.hasMatch())
        return name.left(match.capturedStart());
    return name;
}

bool Person::isNamed() const
{
    bool numeric = false;
    name.toLongLong(&numeric);
    return !numeric && !name.isEmpty();
}

std::optional<ServerVersion> ServerVersion::parse(const QString &text)
{
    // "33.0.1.2" or "36.0.0 dev": the leading run of digits and dots.
    QString numeric;
    for (const QChar c : text) {
        if (c.isDigit() || c == u'.')
            numeric += c;
        else if (!numeric.isEmpty())
            break;
    }
    const auto parts = numeric.split(u'.', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return std::nullopt;
    ServerVersion version;
    bool ok = false;
    version.major = parts[0].toInt(&ok);
    if (!ok)
        return std::nullopt;
    if (parts.size() > 1)
        version.minor = parts[1].toInt();
    if (parts.size() > 2)
        version.patch = parts[2].toInt();
    return version;
}

QString ServerVersion::toString() const
{
    return QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch);
}

namespace {
struct FeatureInfo
{
    ServerFeature feature;
    const char16_t *name;
    FeatureOrigin origin;
};

constexpr std::array<FeatureInfo, size_t(ServerFeature::Count_)> featureTable{{
    {ServerFeature::PhotosDAV, u"photosDAV", FeatureOrigin::Core},
    {ServerFeature::Places, u"places", FeatureOrigin::Core},
    {ServerFeature::Recognize, u"recognize", FeatureOrigin::Core},
    {ServerFeature::Systemtags, u"systemtags", FeatureOrigin::Core},
    {ServerFeature::Trashbin, u"trashbin", FeatureOrigin::Core},
    {ServerFeature::Notifications, u"notifications", FeatureOrigin::Core},
    {ServerFeature::Comments, u"comments", FeatureOrigin::Core},
    {ServerFeature::PublicLinks, u"publicLinks", FeatureOrigin::Core},
    {ServerFeature::MetadataEdit, u"metadataEdit", FeatureOrigin::Core},
    {ServerFeature::NotifyPush, u"notifyPush", FeatureOrigin::Core},
    {ServerFeature::AlbumCover, u"albumCover", FeatureOrigin::Extended},
    {ServerFeature::AlbumDescription, u"albumDescription", FeatureOrigin::Extended},
    {ServerFeature::AlbumComments, u"albumComments", FeatureOrigin::Extended},
    {ServerFeature::AlbumLastModified, u"albumLastModified", FeatureOrigin::Extended},
    {ServerFeature::AlbumFilterTags, u"albumFilterTags", FeatureOrigin::Extended},
    {ServerFeature::PlaceCountry, u"placeCountry", FeatureOrigin::Extended},
    {ServerFeature::TimelineDays, u"timelineDays", FeatureOrigin::Extended},
    {ServerFeature::Captions, u"captions", FeatureOrigin::Extended},
    {ServerFeature::CaptionsSearchable, u"captionsSearchable", FeatureOrigin::Extended},
    {ServerFeature::VideoRenditions, u"videoRenditions", FeatureOrigin::Extended},
    {ServerFeature::OnThisDayNotifications, u"onThisDayNotifications", FeatureOrigin::Extended},
    {ServerFeature::UnifiedSearchPhotos, u"unifiedSearchPhotos", FeatureOrigin::Extended},
    {ServerFeature::FolderPreviews, u"folderPreviews", FeatureOrigin::Extended},
    {ServerFeature::TaskText2Text, u"taskText2Text", FeatureOrigin::Assistant},
    {ServerFeature::TaskOCR, u"taskOCR", FeatureOrigin::Assistant},
    {ServerFeature::TaskAnalyzeImages, u"taskAnalyzeImages", FeatureOrigin::Assistant},
    {ServerFeature::PhotosCapability, u"photosCapability", FeatureOrigin::Companion},
    {ServerFeature::ConfigAPI, u"configAPI", FeatureOrigin::Companion},
    {ServerFeature::SyncFeed, u"syncFeed", FeatureOrigin::Companion},
    {ServerFeature::ContentHash, u"contentHash", FeatureOrigin::Companion},
    {ServerFeature::RecognizeKeyAPI, u"recognizeKeyAPI", FeatureOrigin::Companion},
    {ServerFeature::AlbumChangeTag, u"albumChangeTag", FeatureOrigin::Companion},
    {ServerFeature::MediaDuration, u"mediaDuration", FeatureOrigin::Companion},
}};
} // namespace

QString featureName(ServerFeature feature)
{
    return QString::fromUtf16(featureTable[size_t(feature)].name);
}

std::optional<ServerFeature> featureFromName(const QString &name)
{
    for (const auto &info : featureTable) {
        if (name == QStringView(info.name))
            return info.feature;
    }
    return std::nullopt;
}

FeatureOrigin featureOrigin(ServerFeature feature)
{
    return featureTable[size_t(feature)].origin;
}

QStringList PhotosUserConfig::keys()
{
    return {QStringLiteral("croppedLayout"),     QStringLiteral("gridDensity"),
            QStringLiteral("photosLocation"),    QStringLiteral("photosSourceFolders"),
            QStringLiteral("smartAlbums"),       QStringLiteral("albumsSortOrder"),
            QStringLiteral("albumPhotosSortOrder"), QStringLiteral("onThisDayNotifications")};
}

void PhotosUserConfig::apply(const QString &key, const QString &rawValue)
{
    if (key == u"croppedLayout") {
        croppedLayout = rawValue == u"true";
    } else if (key == u"gridDensity") {
        gridDensity = rawValue;
    } else if (key == u"photosLocation") {
        if (rawValue.startsWith(u'/'))
            photosLocation = rawValue;
    } else if (key == u"photosSourceFolders") {
        const auto doc = QJsonDocument::fromJson(rawValue.toUtf8());
        QStringList folders;
        for (const auto &value : doc.array()) {
            if (value.isString() && !value.toString().isEmpty())
                folders.append(value.toString());
        }
        if (!folders.isEmpty())
            photosSourceFolders = folders;
    } else if (key == u"smartAlbums") {
        smartAlbumsJson = rawValue;
    } else if (key == u"albumsSortOrder") {
        albumsSortOrder = rawValue;
    } else if (key == u"albumPhotosSortOrder") {
        albumPhotosSortOrder = rawValue;
    } else if (key == u"onThisDayNotifications") {
        onThisDayNotifications = rawValue == u"true";
    }
}

std::optional<QString> PhotosUserConfig::rawValue(const QString &key) const
{
    if (key == u"croppedLayout")
        return croppedLayout ? QStringLiteral("true") : QStringLiteral("false");
    if (key == u"gridDensity")
        return gridDensity.isEmpty() ? std::nullopt : std::optional(gridDensity);
    if (key == u"photosLocation")
        return photosLocation;
    if (key == u"photosSourceFolders")
        return QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(photosSourceFolders)).toJson(QJsonDocument::Compact));
    if (key == u"smartAlbums")
        return smartAlbumsJson.isEmpty() ? std::nullopt : std::optional(smartAlbumsJson);
    if (key == u"albumsSortOrder")
        return albumsSortOrder.isEmpty() ? std::nullopt : std::optional(albumsSortOrder);
    if (key == u"albumPhotosSortOrder")
        return albumPhotosSortOrder.isEmpty() ? std::nullopt : std::optional(albumPhotosSortOrder);
    if (key == u"onThisDayNotifications" && onThisDayNotifications)
        return *onThisDayNotifications ? QStringLiteral("true") : QStringLiteral("false");
    return std::nullopt;
}

QJsonObject PhotosUserConfig::toJson() const
{
    QJsonObject json;
    for (const auto &key : keys()) {
        if (const auto value = rawValue(key))
            json[key] = *value;
    }
    return json;
}

PhotosUserConfig PhotosUserConfig::fromJson(const QJsonObject &json)
{
    PhotosUserConfig config;
    for (auto it = json.begin(); it != json.end(); ++it)
        config.apply(it.key(), it.value().toString());
    return config;
}

ServerFeatures::ServerFeatures()
    : imageMimeTypes(MimeTypes::defaultImages())
    , videoMimeTypes(MimeTypes::defaultVideos())
{
}

bool ServerFeatures::hasExtendedFeatures() const
{
    for (const auto feature : enabled) {
        const auto origin = featureOrigin(feature);
        if (origin == FeatureOrigin::Extended || origin == FeatureOrigin::Companion)
            return true;
    }
    return false;
}

ServerFeatures ServerFeatures::removing(const QSet<ServerFeature> &features) const
{
    ServerFeatures copy = *this;
    copy.enabled.subtract(features);
    if (features.contains(ServerFeature::ConfigAPI) || features.contains(ServerFeature::PhotosCapability)) {
        copy.userConfig.smartAlbumsJson.clear();
        copy.userConfig.albumsSortOrder.clear();
        copy.userConfig.albumPhotosSortOrder.clear();
    }
    if (features.contains(ServerFeature::OnThisDayNotifications))
        copy.userConfig.onThisDayNotifications.reset();
    return copy;
}

ServerFeatures ServerFeatures::coreOnly() const
{
    QSet<ServerFeature> nonCore;
    for (const auto feature : enabled) {
        if (featureOrigin(feature) != FeatureOrigin::Core)
            nonCore.insert(feature);
    }
    return removing(nonCore);
}

QJsonObject ServerFeatures::toJson() const
{
    QJsonArray features;
    for (const auto feature : enabled)
        features.append(featureName(feature));
    return {
        {QStringLiteral("serverVersion"), serverVersion.toString()},
        {QStringLiteral("photosAppVersion"), photosAppVersion},
        {QStringLiteral("enabled"), features},
        {QStringLiteral("imageMimeTypes"), QJsonArray::fromStringList(imageMimeTypes)},
        {QStringLiteral("videoMimeTypes"), QJsonArray::fromStringList(videoMimeTypes)},
        {QStringLiteral("userConfig"), userConfig.toJson()},
        {QStringLiteral("nomediaPaths"), QJsonArray::fromStringList(nomediaPaths)},
        {QStringLiteral("maxParallelChunkUploads"), maxParallelChunkUploads},
        {QStringLiteral("themingColor"), themingColor},
        {QStringLiteral("detectedAt"), detectedAt},
        {QStringLiteral("fingerprint"), fingerprint},
    };
}

static QStringList stringList(const QJsonValue &value)
{
    QStringList list;
    for (const auto &item : value.toArray())
        list.append(item.toString());
    return list;
}

ServerFeatures ServerFeatures::fromJson(const QJsonObject &json)
{
    ServerFeatures features;
    features.serverVersion = ServerVersion::parse(json[u"serverVersion"].toString()).value_or(ServerVersion{});
    features.photosAppVersion = json[u"photosAppVersion"].toString();
    for (const auto &name : stringList(json[u"enabled"])) {
        if (const auto feature = featureFromName(name))
            features.enabled.insert(*feature);
    }
    if (json.contains(u"imageMimeTypes"))
        features.imageMimeTypes = stringList(json[u"imageMimeTypes"]);
    if (json.contains(u"videoMimeTypes"))
        features.videoMimeTypes = stringList(json[u"videoMimeTypes"]);
    features.userConfig = PhotosUserConfig::fromJson(json[u"userConfig"].toObject());
    features.nomediaPaths = stringList(json[u"nomediaPaths"]);
    features.maxParallelChunkUploads = json[u"maxParallelChunkUploads"].toInt(5);
    features.themingColor = json[u"themingColor"].toString();
    features.detectedAt = json[u"detectedAt"].toDouble();
    features.fingerprint = json[u"fingerprint"].toString();
    return features;
}

namespace MimeTypes {
QStringList defaultImages()
{
    return {QStringLiteral("image/jpeg"), QStringLiteral("image/png"),  QStringLiteral("image/heic"),
            QStringLiteral("image/heif"), QStringLiteral("image/webp"), QStringLiteral("image/avif")};
}

QStringList defaultVideos()
{
    return {QStringLiteral("video/mp4"), QStringLiteral("video/quicktime")};
}

QStringList extras()
{
    return {QStringLiteral("image/tiff"), QStringLiteral("image/x-dcraw")};
}

std::optional<MediaKind> kindOf(const QString &mime)
{
    if (mime.startsWith(u"image/"))
        return MediaKind::Image;
    if (mime.startsWith(u"video/"))
        return MediaKind::Video;
    return std::nullopt;
}

bool isRaw(const QString &mime, const QString &name)
{
    if (mime == u"image/x-dcraw" || mime == u"image/x-adobe-dng")
        return true;
    static const QStringList rawExtensions{QStringLiteral("dng"), QStringLiteral("cr2"), QStringLiteral("cr3"),
                                           QStringLiteral("nef"), QStringLiteral("arw"), QStringLiteral("raf"),
                                           QStringLiteral("orf"), QStringLiteral("rw2")};
    const auto dot = name.lastIndexOf(u'.');
    return dot >= 0 && rawExtensions.contains(name.mid(dot + 1).toLower());
}
} // namespace MimeTypes

QString Account::folderName() const
{
    // Stable, short and safe on every file system.
    return QString::fromLatin1(QCryptographicHash::hash(id().toUtf8(), QCryptographicHash::Sha256).toHex().left(24));
}

QString Account::host() const
{
    const QUrl url(serverUrl);
    QString host = url.host();
    if (url.port() > 0)
        host += u':' + QString::number(url.port());
    const auto path = url.path();
    if (!path.isEmpty() && path != u"/")
        host += path;
    return host;
}

QJsonObject Account::toJson() const
{
    return {{QStringLiteral("serverUrl"), serverUrl},     {QStringLiteral("userId"), userId},
            {QStringLiteral("loginName"), loginName},     {QStringLiteral("displayName"), displayName},
            {QStringLiteral("signedOut"), signedOut}};
}

Account Account::fromJson(const QJsonObject &json)
{
    Account account;
    account.serverUrl = json[u"serverUrl"].toString();
    account.userId = json[u"userId"].toString();
    account.loginName = json[u"loginName"].toString();
    account.displayName = json[u"displayName"].toString();
    account.signedOut = json[u"signedOut"].toBool();
    return account;
}

} // namespace ncp
