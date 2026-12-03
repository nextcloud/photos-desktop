// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosCore/SmartOfflineManager.swift.

#include "SmartOfflineManager.h"

#include "Session.h"
#include "media/ImagePipeline.h"
#include "media/PreviewStorage.h"
#include "net/Http.h"
#include "net/PhotosApi.h"
#include "store/AccountStore.h"
#include "store/SmartOfflineStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkInformation>
#include <QSaveFile>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <objc/message.h>
#include <objc/runtime.h>
#endif

Q_LOGGING_CATEGORY(lcSmartOffline, "ncp.smartoffline")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace SO = domain::SmartOffline;

struct SmartOfflineManager::KeptIndex
{
    QMutex mutex;
    QHash<FileId, std::tuple<QString, QString, SO::Quality>> entries; // etag, absolute file, quality
};

namespace {
QString fileName(FileId fileId, const QString &etag, const QString &suffix)
{
    return QString::number(fileId) + u'-' +
           QString::fromLatin1(QCryptographicHash::hash(etag.toUtf8(), QCryptographicHash::Md5).toHex().left(10)) + suffix;
}
} // namespace

SmartOfflineManager *SmartOfflineManager::of(Session *session)
{
    if (!session)
        return nullptr;
    if (auto *existing = session->findChild<SmartOfflineManager *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    return new SmartOfflineManager(session);
}

SmartOfflineManager::SmartOfflineManager(Session *session)
    : QObject(session)
    , m_session(session)
    , m_directory(session->dataDirectory() + u"/SmartOffline"_s)
    , m_kept(std::make_shared<KeptIndex>())
    , m_cancel(std::make_shared<net::CancelToken>())
{
    QDir().mkpath(m_directory);
    m_pool.setMaxThreadCount(1);
    // The pipeline asks before it goes to the server.
    const std::shared_ptr<KeptIndex> shared = m_kept;
    session->pipeline()->setKeptPreviewResolver([shared](FileId fileId, const QString &etag, int bucket) -> QString {
        if (bucket > SO::previewSize)
            return {};
        QMutexLocker lock(&shared->mutex);
        const auto it = shared->entries.constFind(fileId);
        if (it == shared->entries.cend() || std::get<0>(*it) != etag || std::get<2>(*it) != SO::Quality::Screen)
            return {};
        return std::get<1>(*it);
    });
    // After every sync (throttled), and when the network becomes unmetered.
    connect(session, &Session::syncChanged, this, [this] {
        if (m_session->syncState() == int(store::SyncStatus::State::Idle))
            requestPass();
    });
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered)) {
        connect(QNetworkInformation::instance(), &QNetworkInformation::isMeteredChanged, this, [this](bool metered) {
            if (!metered)
                requestPass(true);
        });
    }
    reloadIndex();
}

SmartOfflineManager::~SmartOfflineManager()
{
    m_cancel->cancel();
    m_pool.waitForDone(10'000);
}

SO::Budget SmartOfflineManager::budget()
{
    return SO::budgetFromString(QSettings().value(u"smartOffline/budget"_s, SO::toString(SO::defaultBudget)).toString());
}

void SmartOfflineManager::setBudget(SO::Budget budget)
{
    QSettings().setValue(u"smartOffline/budget"_s, SO::toString(budget));
}

SO::Quality SmartOfflineManager::quality()
{
    return SO::qualityFromString(QSettings().value(u"smartOffline/quality"_s, SO::toString(SO::Quality::Screen)).toString());
}

void SmartOfflineManager::setQuality(SO::Quality quality)
{
    QSettings().setValue(u"smartOffline/quality"_s, SO::toString(quality));
}

bool SmartOfflineManager::isPowerSaving()
{
#if defined(Q_OS_WIN)
    SYSTEM_POWER_STATUS status;
    return GetSystemPowerStatus(&status) && status.SystemStatusFlag == 1; // battery saver
#elif defined(Q_OS_MACOS)
    // [[NSProcessInfo processInfo] isLowPowerModeEnabled]
    Class processInfoClass = objc_getClass("NSProcessInfo");
    if (!processInfoClass)
        return false;
    auto send = reinterpret_cast<id (*)(id, SEL)>(objc_msgSend);
    id info = send(reinterpret_cast<id>(processInfoClass), sel_registerName("processInfo"));
    if (!info)
        return false;
    auto sendBool = reinterpret_cast<BOOL (*)(id, SEL)>(objc_msgSend);
    return sendBool(info, sel_registerName("isLowPowerModeEnabled"));
#elif defined(Q_OS_LINUX)
    // power-profiles-daemon and the firmware's profile: "low-power" while saving power.
    QFile profile(u"/sys/firmware/acpi/platform_profile"_s);
    return profile.open(QIODevice::ReadOnly) && profile.readAll().trimmed() == "low-power";
#else
    return false;
#endif
}

bool SmartOfflineManager::isMetered()
{
    if (!QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered))
        return false;
    const auto *info = QNetworkInformation::instance();
    return info->isMetered() || info->transportMedium() == QNetworkInformation::TransportMedium::Cellular;
}

bool SmartOfflineManager::mayDownloadNow(QString *why)
{
    bool connected = true;
    bool metered = false;
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered)) {
        const auto *info = QNetworkInformation::instance();
        metered = isMetered();
        if (info->supports(QNetworkInformation::Feature::Reachability))
            connected = info->reachability() != QNetworkInformation::Reachability::Disconnected;
    }
    const bool saving = isPowerSaving();
    if (why)
        *why = !connected ? u"offline"_s : metered ? u"metered"_s : saving ? u"powerSaving"_s : QString();
    return SO::mayDownload(connected, metered, saving);
}

void SmartOfflineManager::reloadIndex()
{
    const QString path = m_session->databasePath();
    const QString directory = m_directory;
    using Entries = QHash<FileId, std::tuple<QString, QString, SO::Quality>>;
    QtConcurrent::run(&m_pool, [path, directory] {
        Entries entries;
        QVariantMap summary;
        try {
            store::AccountStore store(path, store::Database::Mode::ReadOnly);
            store::SmartOfflineStore smart(store.db());
            for (const auto &row : smart.kept())
                entries.insert(row.fileId, {row.etag, QDir(directory).filePath(row.localPath), row.quality});
            const auto s = smart.summary();
            summary = {{u"count"_s, s.count},       {u"bytes"_s, double(s.bytes)},   {u"favorites"_s, s.favorites},
                       {u"onThisDay"_s, s.onThisDay}, {u"albums"_s, s.albums},
                       {u"recentSince"_s, s.recentSince ? QVariant(*s.recentSince) : QVariant()}};
        } catch (const store::SqlError &error) {
            qCWarning(lcSmartOffline) << error.message();
        }
        return std::pair(entries, summary);
    }).then(this, [this](const std::pair<Entries, QVariantMap> &result) {
        {
            QMutexLocker lock(&m_kept->mutex);
            m_kept->entries = result.first;
        }
        m_summary = result.second;
        Q_EMIT changed();
    });
}

QString SmartOfflineManager::keptPreview(FileId fileId, const QString &etag, int bucket) const
{
    if (bucket > SO::previewSize)
        return {};
    const auto &index = m_kept;
    QMutexLocker lock(&index->mutex);
    const auto it = index->entries.constFind(fileId);
    return it != index->entries.cend() && std::get<0>(*it) == etag && std::get<2>(*it) == SO::Quality::Screen ? std::get<1>(*it) : QString();
}

QString SmartOfflineManager::keptOriginal(FileId fileId, const QString &etag) const
{
    const auto &index = m_kept;
    QMutexLocker lock(&index->mutex);
    const auto it = index->entries.constFind(fileId);
    return it != index->entries.cend() && std::get<0>(*it) == etag && std::get<2>(*it) == SO::Quality::Original ? std::get<1>(*it) : QString();
}

bool SmartOfflineManager::isKept(FileId fileId) const
{
    const auto &index = m_kept;
    QMutexLocker lock(&index->mutex);
    return index->entries.contains(fileId);
}

void SmartOfflineManager::requestPass(bool force)
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (m_running) {
        m_again = m_again || force;
        return;
    }
    if (!force && m_lastPass > 0 && now - m_lastPass < passInterval)
        return;
    m_running = true;
    m_lastPass = now;
    m_cancel->reset();
    const QString path = m_session->databasePath();
    const QString directory = m_directory;
    const net::ServerConnection connection = m_session->connection();
    const auto budget = SmartOfflineManager::budget();
    const auto quality = SmartOfflineManager::quality();
    const auto cancel = m_cancel;
    QtConcurrent::run(&m_pool, [path, directory, connection, budget, quality, cancel] {
        return runPass(path, directory, connection, budget, quality, cancel);
    }).then(this, [this](const Outcome &outcome) {
        m_running = false;
        m_last = {{u"downloaded"_s, outcome.downloaded},
                  {u"evicted"_s, outcome.evicted},
                  {u"remaining"_s, outcome.remaining},
                  {u"skipped"_s, outcome.skipped},
                  {u"error"_s, outcome.error},
                  {u"at"_s, QDateTime::currentSecsSinceEpoch()}};
        qCInfo(lcSmartOffline) << "pass:" << outcome.downloaded << "downloaded," << outcome.evicted << "removed,"
                               << outcome.remaining << "left" << outcome.skipped << outcome.error;
        reloadIndex();
        Q_EMIT changed();
        if (m_again) {
            m_again = false;
            requestPass(true);
        }
    });
}

void SmartOfflineManager::removeAll()
{
    m_cancel->cancel();
    const QString path = m_session->databasePath();
    const QString directory = m_directory;
    QtConcurrent::run(&m_pool, [path, directory] {
        store::AccountStore store(path);
        store::SmartOfflineStore(store.db()).removeAll();
        QDir dir(directory);
        for (const auto &name : dir.entryList(QDir::Files))
            dir.remove(name);
    }).then(this, [this] { reloadIndex(); });
}

SmartOfflineManager::Outcome SmartOfflineManager::runPass(const QString &databasePath, const QString &directory,
                                                          const net::ServerConnection &connection, SO::Budget budget,
                                                          SO::Quality quality, const net::CancelTokenPtr &cancel)
{
    Outcome outcome;
    try {
        store::AccountStore store(databasePath);
        store::SmartOfflineStore smart(store.db());
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const auto ranked = SO::rank(smart.candidates(now), domain::CacheImportance::Scorer(now));
        const auto rows = smart.kept();
        std::vector<SO::Kept> kept;
        QList<FileId> keptIds;
        QHash<FileId, QString> files;
        qint64 previewBytes = 0;
        int previews = 0;
        for (const auto &row : rows) {
            const QString file = QDir(directory).filePath(row.localPath);
            const QFileInfo info(file);
            if (!info.exists())
                continue; // gone from the disk: downloaded again if still wanted (its row is replaced)
            // The file's time is when the pipeline last read it (or when it was downloaded): the LRU's "last used".
            kept.push_back({row.fileId, row.etag, row.bytes, info.lastModified().toSecsSinceEpoch(), row.quality});
            keptIds.append(row.fileId);
            files.insert(row.fileId, file);
            if (row.quality == SO::Quality::Screen) {
                previewBytes += row.bytes;
                ++previews;
            }
        }
        const auto plan = SO::plan(ranked, kept, smart.present(keptIds), SO::bytes(budget), quality,
                                   previews > 0 ? previewBytes / previews : SO::defaultPreviewBytes);
        // Removing never waits for the network.
        QList<FileId> evicted;
        for (const auto id : plan.evictions) {
            QFile::remove(files.value(id));
            evicted.append(id);
        }
        smart.remove(evicted);
        outcome.evicted = int(evicted.size());
        QHash<FileId, SO::Reason> reasons;
        for (const auto &entry : ranked) {
            if (plan.wanted.contains(entry.candidate.fileId) && keptIds.contains(entry.candidate.fileId))
                reasons.insert(entry.candidate.fileId, entry.reason);
        }
        smart.updateReasons(reasons);
        if (plan.downloads.empty())
            return outcome;
        if (!mayDownloadNow(&outcome.skipped)) {
            outcome.remaining = int(plan.downloads.size());
            return outcome;
        }
        const net::PhotosApi api(connection, cancel);
        auto &http = net::HttpClient::forCurrentThread();
        for (const auto &entry : plan.downloads) {
            if (cancel->isCancelled())
                break;
            if (outcome.downloaded >= foregroundLimit) {
                ++outcome.remaining;
                continue;
            }
            const auto &candidate = entry.candidate;
            const auto keptQuality = SO::quality(candidate.isVideo, quality);
            net::Request request;
            request.headers = connection.standardHeaders();
            QString name;
            QByteArray data;
            if (keptQuality == SO::Quality::Screen) {
                request.url = api.previewUrl(candidate.fileId, SO::previewSize, candidate.etag);
                const auto response = http.send(request, cancel);
                if (!response.isSuccess())
                    continue; // no preview (yet): another pass tries again
                data = media::PreviewStorage::encodeForDisk(response.data);
                name = fileName(candidate.fileId, candidate.etag, u".img"_s);
            } else {
                const auto item = store.item(candidate.fileId);
                if (!item)
                    continue;
                request.url = connection.filesUrl(item->path);
                const auto response = http.send(request, cancel);
                if (!response.isSuccess())
                    continue;
                data = response.data;
                const QString suffix = QFileInfo(item->path).suffix();
                name = fileName(candidate.fileId, candidate.etag, suffix.isEmpty() ? QString() : u'.' + suffix.toLower());
            }
            QSaveFile file(QDir(directory).filePath(name));
            if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
                continue;
            smart.insert({candidate.fileId, candidate.etag, keptQuality, name, qint64(data.size()),
                          double(QDateTime::currentSecsSinceEpoch()), entry.reason});
            ++outcome.downloaded;
        }
    } catch (const net::NetworkError &error) {
        if (error.kind() != net::NetworkError::Kind::Cancelled)
            outcome.error = error.description();
    } catch (const store::SqlError &error) {
        outcome.error = error.message();
    }
    return outcome;
}

QVariantMap SmartOfflineManager::state() const
{
    QVariantMap map = m_last;
    map.insert(m_summary);
    const auto &index = m_kept;
    {
        QMutexLocker lock(&index->mutex);
        map.insert(u"kept"_s, int(index->entries.size()));
    }
    QString why;
    map.insert(u"mayDownload"_s, mayDownloadNow(&why));
    map.insert(u"why"_s, why);
    map.insert(u"budget"_s, SO::toString(budget()));
    map.insert(u"quality"_s, SO::toString(quality()));
    map.insert(u"running"_s, m_running);
    map.insert(u"directory"_s, m_directory);
    return map;
}

} // namespace ncp::core
