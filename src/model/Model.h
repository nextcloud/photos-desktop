// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Value types of the app (SPEC §4.1 `model`): media items, collections, accounts, server features. No I/O.
// Ported from photos-apple: PhotosModel/MediaItem.swift, Collections.swift, ServerFeatures.swift, MimeTypes.swift.

#pragma once

#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

namespace ncp {

using FileId = qint64;

enum class MediaKind { Image, Video };

QString toString(MediaKind kind);
std::optional<MediaKind> mediaKindFromString(const QString &value);

/// Nextcloud DAV permission letters (`oc:permissions`), e.g. `RGDNVW`.
struct Permissions
{
    QString raw;
    bool canShare() const { return raw.contains(u'R'); }
    bool canDelete() const { return raw.contains(u'D'); }
    bool canRename() const { return raw.contains(u'N'); }
    bool canMove() const { return raw.contains(u'V'); }
    bool canWrite() const { return raw.contains(u'W'); }
    bool isShared() const { return raw.contains(u'S'); }
    bool isMounted() const { return raw.contains(u'M'); }
    bool operator==(const Permissions &) const = default;
};

/// One photo or video on the server, as kept in the local index (SPEC §5.4.1). Times are Unix seconds.
struct MediaItem
{
    FileId fileId = 0;
    /// Path relative to the user's files root, starting with `/`, e.g. `/Photos/2026/IMG_1.HEIC`. For a child of
    /// someone else's collection (`isCollectionChild()`), the path below the DAV root without a leading slash.
    QString path;
    QString name;
    QString mimeType;
    MediaKind kind = MediaKind::Image;
    qint64 size = 0;
    /// ETag without quotes.
    QString etag;
    double modifiedAt = 0;
    std::optional<double> uploadedAt;
    std::optional<double> capturedAt;
    /// UTC offset of the capture time in seconds (EXIF `OffsetTimeOriginal`), when known.
    std::optional<int> captureOffset;
    std::optional<int> width;
    std::optional<int> height;
    std::optional<double> latitude;
    std::optional<double> longitude;
    std::optional<double> altitude;
    QString place;
    QString placeCountry;
    bool isFavorite = false;
    Permissions permissions{QStringLiteral("RGDNVW")};
    /// `nc:mount-type`: empty for own storage, `shared`, `group`, `external`…
    QString mountType;
    QString ownerId;
    QString ownerDisplayName;
    bool hasPreview = true;
    QString blurhash;
    /// File id of the other half of a Live Photo.
    std::optional<FileId> livePhotoPeer;
    /// True for the motion (MOV) part of a Live Photo (`nc:hidden`); never shown as its own item.
    bool isLivePhotoVideo = false;
    QString caption;
    bool isArchived = false;
    std::optional<double> duration;

    /// Capture time, else modification time (the web app's sort key).
    double timestamp() const { return capturedAt.value_or(modifiedAt); }
    bool isLivePhoto() const { return kind == MediaKind::Image && livePhotoPeer.has_value(); }
    bool hasLocation() const;
    bool isOwnStorage() const { return mountType.isEmpty(); }
    static inline const QString collectionChildMountType = QStringLiteral("photos-collection");
    bool isCollectionChild() const { return mountType == collectionChildMountType; }
    double aspectRatio() const;
    QString directory() const;

    bool operator==(const MediaItem &) const = default;
};

enum class AlbumKind { Own, Shared, PublicLink };
QString toString(AlbumKind kind);
AlbumKind albumKindFromString(const QString &value);

struct Collaborator
{
    enum class Kind { User = 0, Group = 1, PublicLink = 3, Circle = 7 };
    QString id;
    QString label;
    Kind type = Kind::User;
    bool operator==(const Collaborator &) const = default;
};

/// Filters of an album (extended servers): which photos it gathers by itself.
struct AlbumFilters
{
    QJsonObject json;
    bool isEmpty() const { return json.isEmpty(); }
    bool operator==(const AlbumFilters &) const = default;
};

struct Album
{
    AlbumKind kind = AlbumKind::Own;
    /// DAV collection name (shared albums: `title (owner)`).
    QString name;
    QString title;
    QString ownerId;
    QString ownerDisplayName;
    QString location;
    QString description;
    std::optional<FileId> coverFileId;
    std::optional<FileId> lastPhotoFileId;
    int itemCount = 0;
    std::optional<double> dateStart;
    std::optional<double> dateEnd;
    AlbumFilters filters;
    QList<Collaborator> collaborators;
    std::optional<int> serverAlbumId;
    std::optional<double> lastModified;
    QString publicToken;

    /// Store key: `<kind>:<name>`.
    QString id() const { return toString(kind) + u':' + name; }
    std::optional<FileId> displayCover() const { return coverFileId ? coverFileId : lastPhotoFileId; }
    /// The title of a shared album without the ` (owner)` suffix the server adds.
    static QString titleWithoutOwnerSuffix(const QString &name, const QString &ownerId);
    bool operator==(const Album &) const = default;
};

struct Place
{
    QString name;
    QString countryCode;
    int itemCount = 0;
    std::optional<FileId> coverFileId;
    bool operator==(const Place &) const = default;
};

struct Person
{
    QString name;
    int itemCount = 0;
    std::optional<FileId> coverFileId;
    bool isNamed() const;
    bool operator==(const Person &) const = default;
};

struct Tag
{
    qint64 id = 0;
    QString name;
    bool isUserVisible = true;
    bool isUserAssignable = true;
    bool canAssign = true;
    int itemCount = 0;
    bool operator==(const Tag &) const = default;
};

/// `major.minor.patch` of the Nextcloud server.
struct ServerVersion
{
    int major = 0;
    int minor = 0;
    int patch = 0;
    static constexpr int minimumSupportedMajor = 33;
    static std::optional<ServerVersion> parse(const QString &text);
    bool isSupported() const { return major >= minimumSupportedMajor; }
    QString toString() const;
    auto operator<=>(const ServerVersion &) const = default;
};

/// Optional server features the app adapts to (SPEC §5.3). A missing feature hides its UI.
enum class ServerFeature {
    // Core Photos / Nextcloud
    PhotosDAV,
    Places,
    Recognize,
    Systemtags,
    Trashbin,
    Notifications,
    Comments,
    PublicLinks,
    MetadataEdit,
    NotifyPush,
    // Extended (feature branches / newer Photos)
    AlbumCover,
    AlbumDescription,
    AlbumComments,
    AlbumLastModified,
    AlbumFilterTags,
    PlaceCountry,
    TimelineDays,
    Captions,
    CaptionsSearchable,
    VideoRenditions,
    OnThisDayNotifications,
    UnifiedSearchPhotos,
    FolderPreviews,
    // Task processing (Assistant)
    TaskText2Text,
    TaskOCR,
    TaskAnalyzeImages,
    // Companion APIs (SERVER-COMPANION.md)
    PhotosCapability,
    ConfigAPI,
    SyncFeed,
    ContentHash,
    RecognizeKeyAPI,
    AlbumChangeTag,
    MediaDuration,
    Count_
};

enum class FeatureOrigin { Core, Extended, Assistant, Companion };

QString featureName(ServerFeature feature);
std::optional<ServerFeature> featureFromName(const QString &name);
FeatureOrigin featureOrigin(ServerFeature feature);

/// The user's Photos settings that the server keeps (`photos` user config, SPEC §7.25).
struct PhotosUserConfig
{
    bool croppedLayout = false;
    QString gridDensity;
    QString photosLocation = QStringLiteral("/Photos");
    QStringList photosSourceFolders{QStringLiteral("/Photos")};
    std::optional<bool> onThisDayNotifications;
    QString albumsSortOrder;
    QString albumPhotosSortOrder;
    QString smartAlbumsJson;

    static QStringList keys();
    void apply(const QString &key, const QString &rawValue);
    std::optional<QString> rawValue(const QString &key) const;
    QJsonObject toJson() const;
    static PhotosUserConfig fromJson(const QJsonObject &json);
    bool operator==(const PhotosUserConfig &) const = default;
};

struct ServerFeatures
{
    ServerVersion serverVersion;
    QString photosAppVersion;
    QSet<ServerFeature> enabled;
    QStringList imageMimeTypes;
    QStringList videoMimeTypes;
    PhotosUserConfig userConfig;
    QStringList nomediaPaths;
    QString recognizeApiKey;
    int maxParallelChunkUploads = 5;
    QString themingColor;
    double detectedAt = 0;
    QString fingerprint;

    ServerFeatures();
    bool has(ServerFeature feature) const { return enabled.contains(feature); }
    bool hasExtendedFeatures() const;
    ServerFeatures removing(const QSet<ServerFeature> &features) const;
    /// Only what a stock server has (after an extended API vanished).
    ServerFeatures coreOnly() const;
    QStringList allMimeTypes() const { return imageMimeTypes + videoMimeTypes; }

    QJsonObject toJson() const;
    static ServerFeatures fromJson(const QJsonObject &json);
    bool operator==(const ServerFeatures &) const = default;
};

namespace MimeTypes {
QStringList defaultImages();
QStringList defaultVideos();
/// Types the desktop app adds to its own SEARCH (RAW, TIFF) so RAW+JPEG pairs and RAW-only shots are visible.
QStringList extras();
std::optional<MediaKind> kindOf(const QString &mime);
bool isRaw(const QString &mime, const QString &name = {});
} // namespace MimeTypes

/// A logged-in account. Its id is `"<userId> <serverURL>"` (as the Apple app).
struct Account
{
    QString serverUrl;
    QString userId;
    QString loginName;
    QString displayName;
    bool signedOut = false;

    QString id() const { return userId + u' ' + serverUrl; }
    /// File-system safe name for the account's folder.
    QString folderName() const;
    QString host() const;
    QJsonObject toJson() const;
    static Account fromJson(const QJsonObject &json);
    bool operator==(const Account &) const = default;
};

} // namespace ncp
