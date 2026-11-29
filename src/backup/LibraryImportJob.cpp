// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LibraryImportJob.h"

#include "BackupRemote.h"
#include "LibraryImportTakeout.h"
#include "LocalFiles.h"

#include "net/PhotosApi.h"
#include "net/Uploader.h"
#include "store/AccountStore.h"
#include "store/OrganizeStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>
#include <deque>

Q_LOGGING_CATEGORY(lcLibraryImport, "ncp.backup.libraryimport")

using namespace Qt::StringLiterals;

namespace ncp::backup {

// MARK: - Matcher

namespace LibraryImportMatcher {

QString toString(Rule rule)
{
    switch (rule) {
    case Rule::BackupRules: return u"backupRules"_s;
    case Rule::NameAndSize: return u"nameAndSize"_s;
    case Rule::SameMinute: return u"sameMinute"_s;
    }
    return {};
}

QString stem(const QString &name)
{
    QString base = name.toLower();
    const qsizetype dot = base.lastIndexOf(u'.');
    if (dot > 0)
        base.truncate(dot);
    static const QRegularExpression taken(u"^(.+) \\(\\d+\\)$"_s);
    const auto match = taken.match(base);
    return match.hasMatch() ? match.captured(1) : base;
}

LocalResource resource(const LibraryImportItem &item, double time)
{
    LocalResource r;
    r.localIdentifier = item.id;
    r.kind = item.kind;
    r.createdAt = time;
    r.originalName = item.name;
    if (item.size > 0)
        r.byteSize = qint64(item.size);
    QString base = item.name;
    const qsizetype dot = base.lastIndexOf(u'.');
    if (dot > 0)
        base.truncate(dot);
    bool edited = BackupMatcher::isEditedName(item.name);
    for (const auto &suffix : LibraryImportTakeout::editedSuffixes())
        edited = edited || base.endsWith(suffix);
    if (BackupMatcher::isRawName(item.name))
        r.rendition = LocalResource::Rendition::Raw;
    else if (edited)
        r.rendition = LocalResource::Rendition::Edited;
    return r;
}

std::optional<std::pair<RemoteCandidate, Rule>> match(const LibraryImportItem &item, double time, bool timeToTheMinute,
                                                       const std::vector<RemoteCandidate> &candidates)
{
    // The backup's rules first (capture second and size, capture second and name, …).
    const LocalResource local = resource(item, time);
    if (!timeToTheMinute) {
        if (const auto found = BackupMatcher::match(local, candidates, {local}))
            return std::pair{found->candidate, Rule::BackupRules};
    }
    // The same name and size: the file itself, whatever its time says.
    const QString itemStem = stem(item.name);
    for (const auto &candidate : candidates) {
        if (candidate.kind == item.kind && item.size > 0 && candidate.size == qint64(item.size) && stem(candidate.name()) == itemStem)
            return std::pair{candidate, Rule::NameAndSize};
    }
    if (!timeToTheMinute)
        return std::nullopt;
    // Apple's minute times: the same minute with the same size or name, also whole hours apart with the same name
    // (an EXIF time read without its offset).
    const qint64 minute = qint64(time) / 60;
    for (const auto &candidate : candidates) {
        if (candidate.kind != item.kind)
            continue;
        const qint64 seconds = qint64(candidate.capturedAt.value_or(candidate.modifiedAt));
        const bool sameName = BackupMatcher::namesAgree(item.name, candidate.name());
        if (seconds / 60 == minute && (sameName || candidate.size == qint64(item.size)))
            return std::pair{candidate, Rule::SameMinute};
        const qint64 difference = seconds - minute * 60;
        const double hours = std::round(double(difference) / 3600);
        if (sameName && hours != 0 && std::abs(hours) <= 14 && std::abs(difference - qint64(hours) * 3600) < 60)
            return std::pair{candidate, Rule::SameMinute};
    }
    return std::nullopt;
}

} // namespace LibraryImportMatcher

// MARK: - Job

struct LibraryImportJob::Counters
{
    int done = 0;
    int uploaded = 0;
    int uploadedPhotos = 0;
    int uploadedVideos = 0;
    int matched = 0;
    int failed = 0;
    int favorites = 0;
    int captions = 0;
    int locations = 0;
    int archived = 0;
    int albumsCreated = 0;
    qint64 bytes = 0;
    QStringList failures;
    /// A few photos of the import, for the summary's prints.
    QVariantList samples;
};

LibraryImportJob::LibraryImportJob(QObject *parent)
    : QObject(parent)
    , m_cancel(std::make_shared<net::CancelToken>())
{
    qRegisterMetaType<LibraryImportOptions>();
}

LibraryImportJob::~LibraryImportJob() = default;

void LibraryImportJob::requestStop()
{
    m_stop.store(true);
    m_cancel->cancel();
}

store::AccountStore &LibraryImportJob::store()
{
    if (!m_store || m_store->path() != m_options.databasePath)
        m_store = std::make_unique<store::AccountStore>(m_options.databasePath);
    return *m_store;
}

void LibraryImportJob::scan(const LibraryImportOptions &options)
{
    m_options = options;
    m_stop.store(false);
    m_cancel->reset();
    m_problems.clear();
    m_files = LibraryImportFiles::open(options.sources, &m_stop, &m_problems);
    m_plan = LibraryImportPlanner::plan(*m_files, m_problems, &m_stop);
    Q_EMIT planned(planSummary());
}

QVariantMap LibraryImportJob::planSummary() const
{
    QVariantList sources;
    for (const auto &[source, count] : m_plan.sources())
        sources.append(QVariantMap{{u"source"_s, toString(source)}, {u"name"_s, folderName(source)}, {u"count"_s, count}});
    QVariantList skipped;
    for (int reason = 0; reason < libraryImportSkipCount; ++reason) {
        const int count = m_plan.skipped.value(reason);
        if (count > 0)
            skipped.append(QVariantMap{{u"reason"_s, toString(LibraryImportSkip(reason))},
                                       {u"count"_s, count},
                                       {u"examples"_s, m_plan.skippedExamples.value(reason)}});
    }
    QStringList albums;
    for (const auto &album : m_plan.albums)
        albums.append(album.title);
    QVariantMap map{{u"key"_s, m_plan.key},
                    {u"total"_s, int(m_plan.items.size())},
                    {u"photos"_s, m_plan.photoCount()},
                    {u"videos"_s, m_plan.videoCount()},
                    {u"bytes"_s, qint64(m_plan.totalBytes())},
                    {u"sources"_s, sources},
                    {u"albums"_s, albums},
                    {u"skipped"_s, skipped},
                    {u"skippedTotal"_s, m_plan.skippedTotal()},
                    {u"duplicatesInExport"_s, m_plan.duplicatesInExport},
                    {u"duplicatesAcrossSources"_s, m_plan.duplicatesAcrossSources},
                    {u"withoutDetails"_s, m_plan.withoutDetails},
                    {u"zipAvailable"_s, LibraryImportZip::available()}};
    if (const auto years = m_plan.years()) {
        map.insert(u"firstYear"_s, years->first);
        map.insert(u"lastYear"_s, years->second);
    }
    return map;
}

QString LibraryImportJob::destinationFolder(const LibraryImportItem &item, double time) const
{
    QString folder = m_options.destination.trimmed();
    if (folder.isEmpty())
        folder = u"/"_s;
    folder = net::Uploader::joinPath(folder, folderName(item.source));
    if (m_options.byYear && time > 0)
        folder = net::Uploader::joinPath(folder, QString::number(QDateTime::fromSecsSinceEpoch(qint64(time)).date().year()));
    // Hidden or archived in the service: the archive (SPEC §7.13).
    if (item.metadata.hidden)
        folder = u"/.archive"_s + (folder.startsWith(u'/') ? folder : u'/' + folder);
    return folder;
}

void LibraryImportJob::run()
{
    m_stop.store(false);
    m_cancel->reset();
    Counters counters;
    if (!m_files || m_plan.items.empty()) {
        const auto result = summary(counters);
        Q_EMIT finished(result, false, {});
        return;
    }
    auto &db = store().db();
    QHash<QString, store::Organize::ImportItemState> journal;
    try {
        store::Organize::saveImportRun(db, {m_plan.key, m_options.sources, m_options.destination, 0, 0, {}});
        journal = store::Organize::importItems(db, m_plan.key);
    } catch (const store::SqlError &error) {
        Q_EMIT finished(summary(counters), true, error.message());
        return;
    }
    const net::PhotosApi api(m_options.connection, m_cancel);
    const BackupRemote remote(m_options.connection, m_options.features, m_cancel);
    const bool canEditMetadata = m_options.features.has(ServerFeature::MetadataEdit);
    const QStringList sourceFolders = m_options.features.userConfig.photosSourceFolders;
    QList<dav::QName> indexProperties = dav::prop::mediaIndex();
    if (m_options.features.has(ServerFeature::PlaceCountry))
        indexProperties.append(dav::prop::metadataPlaceCountry);
    if (m_options.features.has(ServerFeature::Captions))
        indexProperties.append(dav::prop::metadataCaption);

    // Albums of the export, merged with own albums of the same name.
    QHash<QString, Album> albums;
    auto albumFor = [&](const QString &title) -> std::optional<Album> {
        if (const auto it = albums.constFind(title); it != albums.constEnd())
            return *it;
        Album album;
        album.kind = AlbumKind::Own;
        album.name = QString(title).replace(u'/', u'-').trimmed();
        album.title = album.name;
        if (album.name.isEmpty())
            return std::nullopt;
        try {
            api.createAlbum(album.name);
            ++counters.albumsCreated;
        } catch (const net::NetworkError &error) {
            // 405/409: there is one with this name already.
            if (error.kind() != net::NetworkError::Kind::Conflict && error.status() != 405)
                throw;
        }
        albums.insert(title, album);
        return album;
    };
    auto applyExtras = [&](const LibraryImportItem &item, const QString &path, FileId fileId, bool uploaded) {
        if (item.metadata.favorite) {
            api.setFavorite(path, true);
            ++counters.favorites;
        }
        if (uploaded && !item.metadata.caption.isEmpty() && fileId > 0) {
            // Captions become file comments (stock Nextcloud).
            net::Request request;
            request.method = "POST";
            request.url = m_options.connection.url(u"remote.php/dav/comments/files/"_s + QString::number(fileId));
            request.headers = m_options.connection.standardHeaders();
            request.header("Content-Type", "application/json");
            request.body = QJsonDocument(QJsonObject{{u"actorType"_s, u"users"_s},
                                                     {u"verb"_s, u"comment"_s},
                                                     {u"message"_s, item.metadata.caption.left(1000)}})
                               .toJson(QJsonDocument::Compact);
            const auto response = api.dav().send(request);
            if (response.isSuccess())
                ++counters.captions;
            else
                qCInfo(lcLibraryImport) << "comment not added:" << response.status;
        }
        if (!path.startsWith(u"/.archive/"_s)) {
            for (const auto &title : item.albums) {
                if (const auto album = albumFor(title)) {
                    try {
                        api.addToAlbum(*album, path);
                    } catch (const net::NetworkError &error) {
                        // Already in the album.
                        if (error.kind() != net::NetworkError::Kind::Conflict && error.status() != 412)
                            throw;
                    }
                }
            }
        }
    };

    std::vector<RemoteCandidate> candidates;
    qint64 candidateDay = std::numeric_limits<qint64>::min();
    qint64 bytesTotal = 0;
    for (const auto &item : m_plan.items)
        bytesTotal += qint64(item.size);
    const auto &files = m_files->files();
    QString stopError;

    auto reportProgress = [&](const QString &current) {
        Q_EMIT progress(QVariantMap{{u"done"_s, counters.done},
                                    {u"total"_s, int(m_plan.items.size())},
                                    {u"uploaded"_s, counters.uploaded},
                                    {u"matched"_s, counters.matched},
                                    {u"failed"_s, counters.failed},
                                    {u"bytesDone"_s, counters.bytes},
                                    {u"bytesTotal"_s, bytesTotal},
                                    {u"current"_s, current}});
    };

    // memory-perf: uploads run on a pool of three (Apple's LibraryImporter); what they bring back is recorded here, on
    // the job's thread, so the journal, the counters, the albums and the index have one writer.
    struct UploadResult
    {
        net::UploadedFile uploaded;
        std::optional<MediaItem> indexed;
        bool located = false;
        std::optional<net::NetworkError> networkError;
        QString otherError;
    };
    struct Running
    {
        const LibraryImportItem *item = nullptr;
        QString folder;
        QString localPath;
        bool temporary = false;
        QFuture<UploadResult> future;
    };
    std::deque<Running> running;
    // NCP_IMPORT_LANES: another number of lanes (measurements).
    LibraryImportLanes lanes(qEnvironmentVariableIsSet("NCP_IMPORT_LANES") ? qEnvironmentVariableIntValue("NCP_IMPORT_LANES") : 3);
    m_uploadPool.setMaxThreadCount(lanes.lanes());
    auto removeTemporary = [](const QString &path, bool temporary) {
        if (temporary && !path.isEmpty())
            QDir(QFileInfo(path).absolutePath()).removeRecursively();
    };
    auto recordFailure = [&](const LibraryImportItem &item, const QString &text) {
        ++counters.failed;
        ++counters.done;
        if (counters.failures.size() < 20)
            counters.failures.append(item.name + u": "_s + text);
        try {
            store::Organize::setImportItem(db, m_plan.key, item.id, {u"failed"_s, {}, 0, text});
        } catch (const store::SqlError &) {
        }
    };
    /// Waits for the oldest upload and records it (journal, extras, index). False when the import has to stop.
    auto finishOldest = [&]() {
        Running upload = std::move(running.front());
        running.pop_front();
        upload.future.waitForFinished();
        const UploadResult result = upload.future.result();
        lanes.finish(upload.folder, upload.item->name);
        const LibraryImportItem &item = *upload.item;
        auto cleanUp = qScopeGuard([&] { removeTemporary(upload.localPath, upload.temporary); });
        if (result.networkError) {
            using K = net::NetworkError::Kind;
            const auto kind = result.networkError->kind();
            // Cancelled (pause) or without the server: not journalled, so the next run does it again (resumable).
            if (kind == K::Cancelled)
                return;
            if (kind == K::Offline || kind == K::Unauthorized || kind == K::TimedOut || kind == K::UntrustedCertificate) {
                if (stopError.isEmpty())
                    stopError = result.networkError->description();
                return;
            }
            recordFailure(item, result.networkError->description());
            return;
        }
        if (!result.otherError.isEmpty()) {
            recordFailure(item, result.otherError);
            return;
        }
        try {
            ++counters.uploaded;
            if (item.kind == MediaKind::Image && !item.metadata.hidden && counters.samples.size() < 3)
                counters.samples.append(result.uploaded.fileId);
            (item.kind == MediaKind::Video ? counters.uploadedVideos : counters.uploadedPhotos) += 1;
            if (item.metadata.hidden)
                ++counters.archived;
            if (result.located)
                ++counters.locations;
            // Journalled first: the file is on the server whatever the extras do.
            store::Organize::setImportItem(db, m_plan.key, item.id, {u"uploaded"_s, result.uploaded.path, result.uploaded.fileId, {}});
            applyExtras(item, result.uploaded.path, result.uploaded.fileId, true);
            if (result.indexed) {
                bool below = false;
                for (QString source : sourceFolders) {
                    if (source.isEmpty() || source == u"/")
                        below = true;
                    else if (result.uploaded.path.startsWith(source.endsWith(u'/') ? source : source + u'/'))
                        below = true;
                }
                if (below)
                    store().upsert({*result.indexed});
            }
            ++counters.done;
            counters.bytes += qint64(item.size);
        } catch (const net::NetworkError &error) {
            // The upload is done and journalled; an extra that failed is counted, not uploaded again.
            using K = net::NetworkError::Kind;
            if (error.kind() == K::Offline || error.kind() == K::Unauthorized || error.kind() == K::TimedOut ||
                error.kind() == K::UntrustedCertificate || error.kind() == K::Cancelled) {
                if (stopError.isEmpty() && error.kind() != K::Cancelled)
                    stopError = error.description();
            } else if (counters.failures.size() < 20) {
                counters.failures.append(item.name + u": "_s + error.description());
            }
            ++counters.done;
            counters.bytes += qint64(item.size);
        } catch (const std::exception &error) {
            if (counters.failures.size() < 20)
                counters.failures.append(item.name + u": "_s + QString::fromLocal8Bit(error.what()));
            ++counters.done;
            counters.bytes += qint64(item.size);
        }
        reportProgress({});
    };
    const net::ServerConnection connection = m_options.connection;
    const net::CancelTokenPtr cancel = m_cancel;
    auto startUpload = [&](const LibraryImportItem &item, const QString &localPath, bool temporary, const QString &folder,
                           double time) {
        lanes.start(folder, item.name);
        const std::optional<qint64> modified = time > 0 ? std::optional<qint64>(qint64(time)) : std::nullopt;
        const auto metadata = item.metadata;
        const QString name = item.name;
        running.push_back({&item, folder, localPath, temporary,
                           QtConcurrent::run(&m_uploadPool, [connection, cancel, localPath, folder, name, modified, metadata,
                                                             canEditMetadata, indexProperties]() {
                               // Its own clients: the blocking HTTP client is per thread.
                               UploadResult result;
                               try {
                                   const net::PhotosApi api(connection, cancel);
                                   net::Uploader uploader(connection, cancel);
                                   result.uploaded = uploader.upload(localPath, folder, name, modified);
                                   // Read back: the position the file has, and the index (in the timeline before the
                                   // next sync).
                                   try {
                                       const auto items = api.items({result.uploaded.fileId}, indexProperties);
                                       if (!items.empty())
                                           result.indexed = items.front();
                                   } catch (const net::NetworkError &readError) {
                                       qCInfo(lcLibraryImport) << "could not read back an upload:" << readError.description();
                                   }
                                   if (canEditMetadata && metadata.hasLocation() && (!result.indexed || !result.indexed->hasLocation())) {
                                       const QString fragment = u"<nc:latitude>"_s + QString::number(*metadata.latitude, 'f', 7) +
                                                                u"</nc:latitude><nc:longitude>"_s +
                                                                QString::number(*metadata.longitude, 'f', 7) + u"</nc:longitude>"_s;
                                       try {
                                           api.dav().proppatch(connection.filesUrl(result.uploaded.path),
                                                               {{dav::prop::metadataGps, {fragment, true}}});
                                           result.located = true;
                                           if (result.indexed) {
                                               result.indexed->latitude = metadata.latitude;
                                               result.indexed->longitude = metadata.longitude;
                                           }
                                       } catch (const net::NetworkError &gpsError) {
                                           qCInfo(lcLibraryImport) << "position not written:" << gpsError.description();
                                       }
                                   }
                               } catch (const net::NetworkError &error) {
                                   result.networkError = error;
                               } catch (const std::exception &error) {
                                   result.otherError = QString::fromLocal8Bit(error.what());
                               }
                               return result;
                           })});
    };

    for (const auto &item : m_plan.items) {
        // Uploads that are through are recorded as soon as they are, without waiting for the next free lane.
        while (!running.empty() && running.front().future.isFinished())
            finishOldest();
        if (m_stop.load() || !stopError.isEmpty())
            break;
        const auto state = journal.value(item.id);
        if (state.state == u"uploaded" || state.state == u"matched") {
            // Done in an earlier run of this plan.
            ++counters.done;
            counters.bytes += qint64(item.size);
            if (state.state == u"uploaded")
                ++counters.uploaded;
            else
                ++counters.matched;
            continue;
        }
        reportProgress(item.name);
        const auto &file = files[size_t(item.file)];
        QString localPath;
        bool temporary = false;
        bool handedOver = false;
        auto cleanUp = qScopeGuard([&] {
            if (!handedOver)
                removeTemporary(localPath, temporary);
        });
        try {
            // Free space for the files being uploaded, with room to spare (unpacked files take their room already).
            if (file.archive >= 0) {
                QStorageInfo storage(m_options.scratchDirectory);
                if (storage.isValid() && storage.bytesAvailable() < qint64(file.size) + (200 << 20)) {
                    // Room comes back as the uploads running finish.
                    while (!running.empty() && storage.bytesAvailable() < qint64(file.size) + (200 << 20)) {
                        finishOldest();
                        storage.refresh();
                    }
                    if (storage.bytesAvailable() < qint64(file.size) + (200 << 20)) {
                        stopError = tr("Not enough free space to unpack %1.").arg(item.name);
                        break;
                    }
                }
            }
            // The time to match by: the export's, else the file's own (unpacked first).
            double time = item.metadata.takenAt.value_or(0);
            const bool toTheMinute = item.metadata.takenAt && item.metadata.timeSource == LibraryImportMetadata::TimeSource::CaptureMinute;
            QString error;
            if (!item.metadata.takenAt) {
                localPath = m_files->materialize(file, m_options.scratchDirectory, &temporary, &m_stop, &error);
                if (localPath.isEmpty())
                    throw std::runtime_error(error.toStdString());
                const double mtime = double(QFileInfo(localPath).lastModified().toSecsSinceEpoch());
                time = MediaInfo::read(localPath, item.kind, mtime).captureTime;
            }
            // One SEARCH per day of photos.
            const qint64 day = qint64(std::floor(time / 86400));
            if (day != candidateDay) {
                candidates = remote.candidates(double(day) * 86400 - 3600, double(day + 1) * 86400 + 3600);
                candidateDay = day;
            }
            const auto found = LibraryImportMatcher::match(item, time, toTheMinute, candidates);
            if (found) {
                applyExtras(item, found->first.path, found->first.fileId, false);
                store::Organize::setImportItem(db, m_plan.key, item.id,
                                               {u"matched"_s, found->first.path, found->first.fileId, LibraryImportMatcher::toString(found->second)});
                ++counters.matched;
                if (item.kind == MediaKind::Image && counters.samples.size() < 3)
                    counters.samples.append(found->first.fileId);
                ++counters.done;
                counters.bytes += qint64(item.size);
            } else {
                const QString folder = destinationFolder(item, time);
                // A free lane, and no upload of the same name into the same folder running.
                while (!running.empty() && !lanes.canStart(folder, item.name))
                    finishOldest();
                if (!stopError.isEmpty() || m_stop.load())
                    break;
                if (localPath.isEmpty()) {
                    localPath = m_files->materialize(file, m_options.scratchDirectory, &temporary, &m_stop, &error);
                    if (localPath.isEmpty())
                        throw std::runtime_error(error.toStdString());
                }
                startUpload(item, localPath, temporary, folder, time);
                handedOver = true;
            }
        } catch (const net::NetworkError &error) {
            using K = net::NetworkError::Kind;
            if (error.kind() == K::Cancelled)
                break;
            // Without the server nothing can go on: stop, resumable.
            if (error.kind() == K::Offline || error.kind() == K::Unauthorized || error.kind() == K::TimedOut ||
                error.kind() == K::UntrustedCertificate) {
                stopError = error.description();
                break;
            }
            recordFailure(item, error.description());
        } catch (const std::exception &error) {
            recordFailure(item, QString::fromLocal8Bit(error.what()));
        }
    }
    // The uploads still running are waited for (a pause cancels them: they are done again next time).
    while (!running.empty())
        finishOldest();
    const bool stopped = m_stop.load() || !stopError.isEmpty();
    auto result = summary(counters);
    if (!stopped) {
        try {
            store::Organize::finishImportRun(db, m_plan.key,
                                             QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(result)).toJson(QJsonDocument::Compact)));
        } catch (const store::SqlError &error) {
            qCWarning(lcLibraryImport) << error.message();
        }
        writeReport(result);
    }
    reportProgress({});
    Q_EMIT finished(result, stopped, stopError);
}

QVariantMap LibraryImportJob::summary(const Counters &counters) const
{
    QVariantMap map = planSummary();
    map.insert(u"uploaded"_s, counters.uploaded);
    map.insert(u"uploadedPhotos"_s, counters.uploadedPhotos);
    map.insert(u"uploadedVideos"_s, counters.uploadedVideos);
    map.insert(u"matched"_s, counters.matched);
    map.insert(u"failed"_s, counters.failed);
    map.insert(u"failures"_s, counters.failures);
    map.insert(u"favorites"_s, counters.favorites);
    map.insert(u"captions"_s, counters.captions);
    map.insert(u"locations"_s, counters.locations);
    map.insert(u"archived"_s, counters.archived);
    map.insert(u"albumsCreated"_s, counters.albumsCreated);
    map.insert(u"done"_s, counters.done);
    map.insert(u"samples"_s, counters.samples);
    // "Nothing lost": every photo the exports hold arrived, apart from what is left out on purpose.
    const int notImported = counters.failed + m_plan.skipped.value(int(LibraryImportSkip::UnsupportedType)) +
                            m_plan.skipped.value(int(LibraryImportSkip::UnreadableArchive)) +
                            m_plan.skipped.value(int(LibraryImportSkip::ListedWithoutFile));
    map.insert(u"notImported"_s, notImported);
    map.insert(u"reportPath"_s, QDir(m_options.reportDirectory).filePath(u"library-import-"_s + m_plan.key + u".txt"_s));
    return map;
}

void LibraryImportJob::writeReport(const QVariantMap &summary) const
{
    if (m_options.reportDirectory.isEmpty())
        return;
    QDir().mkpath(m_options.reportDirectory);
    QFile file(summary.value(u"reportPath"_s).toString());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;
    QStringList lines;
    lines << u"Nextcloud Photos – library import"_s << QDateTime::currentDateTime().toString(Qt::ISODate) << QString();
    lines << u"Picked: "_s + m_options.sources.join(u", "_s);
    lines << u"Destination: "_s + m_options.destination;
    lines << u"In the exports: %1 photos, %2 videos"_s.arg(summary.value(u"photos"_s).toInt()).arg(summary.value(u"videos"_s).toInt());
    lines << u"Uploaded: %1"_s.arg(summary.value(u"uploaded"_s).toInt());
    lines << u"Already on the server: %1"_s.arg(summary.value(u"matched"_s).toInt());
    lines << u"Copies within the exports, imported once: %1"_s.arg(summary.value(u"duplicatesInExport"_s).toInt());
    lines << u"The same photo in two exports, imported once: %1"_s.arg(summary.value(u"duplicatesAcrossSources"_s).toInt());
    lines << u"Favourites: %1, captions: %2, positions: %3, archived: %4"_s.arg(summary.value(u"favorites"_s).toInt())
                 .arg(summary.value(u"captions"_s).toInt())
                 .arg(summary.value(u"locations"_s).toInt())
                 .arg(summary.value(u"archived"_s).toInt());
    lines << u"Albums: "_s + summary.value(u"albums"_s).toStringList().join(u", "_s);
    lines << u"Failed: %1"_s.arg(summary.value(u"failed"_s).toInt());
    for (const auto &failure : summary.value(u"failures"_s).toStringList())
        lines << u"  "_s + failure;
    lines << QString() << u"Left out:"_s;
    for (const auto &entry : summary.value(u"skipped"_s).toList()) {
        const auto map = entry.toMap();
        lines << u"  %1: %2 (e.g. %3)"_s.arg(map.value(u"reason"_s).toString())
                     .arg(map.value(u"count"_s).toInt())
                     .arg(map.value(u"examples"_s).toStringList().join(u", "_s));
    }
    file.write(lines.join(u'\n').toUtf8() + '\n');
}

} // namespace ncp::backup
