// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BackupModel.h"

#include "AppModel.h"
#include "backup/BackupLedger.h"
#include "backup/CaptureFreeUp.h"
#include "backup/FolderWatcher.h"
#include "backup/LocalFiles.h"
#include "backup/SystemConditions.h"
#include "CaptureLocalLayer.h"
#include "Policy.h"
#include "QuitGuard.h"
#include "Session.h"
#include "store/AccountStore.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QLoggingCategory>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

Q_LOGGING_CATEGORY(lcBackupModel, "ncp.backup.model")

using namespace Qt::StringLiterals;

namespace ncp::core {

using backup::BackupStatus;
using Phase = backup::BackupStatus::Phase;

namespace {
double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}
} // namespace

BackupModel::BackupModel(AppModel *app, QObject *parent)
    : QObject(parent)
    , m_app(app)
{
    qRegisterMetaType<backup::BackupStatus>();
    qRegisterMetaType<backup::BackupSettings>();
    qRegisterMetaType<backup::ImportRequest>();
    qRegisterMetaType<backup::ImportResult>();
    m_settings = backup::BackupSettings::load(settingsPath());
    // server-verify: an organisation's policy turns backup off (SPEC §5.1.9, Apple §5.1.9).
    m_disabledByPolicy = Policy::load().disableBackup;
    if (m_disabledByPolicy)
        m_settings.enabled = false;
    m_status.phase = m_settings.enabled ? Phase::Idle : Phase::Off;

    m_layer = new CaptureLocalLayer(this); // capture: photos not backed up yet in the Library

    // Quit asks first while a pass or an import from a device runs (the question in the main window).
    QuitGuard::add(this, [this] {
        QStringList running;
        if (m_status.isRunning())
            running << tr("A backup is still running. It continues the next time you start Nextcloud Photos.");
        if (m_importRunning)
            running << tr("An import from a device is still running. It stops when you quit; what is not imported yet "
                          "stays on the device.");
        return running.join(u' ');
    });
    m_conditions = new backup::SystemConditions(this);
    connect(m_conditions, &backup::SystemConditions::changed, this, &BackupModel::updatePause);

    m_watcher = new backup::FolderWatcher(this);
    connect(m_watcher, &backup::FolderWatcher::changed, this, [this] { requestPass(); });

    m_devices = new backup::DeviceWatcher(this);
    connect(m_devices, &backup::DeviceWatcher::devicesChanged, this, &BackupModel::devicesChanged);
    connect(m_devices, &backup::DeviceWatcher::deviceAdded, this, [this](const backup::Device &device) {
        const QString choice = deviceChoice(device.id);
        if (choice == u"ignore")
            return;
        if (choice == u"always" && m_engine) {
            // Automatic import (SPEC §7.18): everything new, in the background.
            m_autoImporting.insert(device.id);
            m_importDevice = device;
            scanImport();
            return;
        }
        Q_EMIT deviceAppeared(device.id, device.label);
    });
    m_devices->start();

    // Failures wait for their back-off; a pass now and then tries them again (cheap: the walk only compares sizes and times).
    m_periodic.setInterval(30 * 60 * 1000);
    connect(&m_periodic, &QTimer::timeout, this, [this] { requestPass(); });
    m_periodic.start();
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, [this] { requestPass(); });
    m_listTimer.setSingleShot(true);
    m_listTimer.setInterval(700);
    connect(&m_listTimer, &QTimer::timeout, this, &BackupModel::refreshLists);
    m_resumeTimer.setSingleShot(true);
    connect(&m_resumeTimer, &QTimer::timeout, this, [this] {
        m_pausedUntil = 0;
        updatePause();
    });

    connect(m_app, &AppModel::sessionChanged, this, &BackupModel::attach);
    attach();
}

BackupModel::~BackupModel()
{
    cancelFreeUp();
    detach();
    // Quitting: every engine has been cancelled; wait until each has really stopped (an upload, a hash, a device
    // transfer ends at its next cancel check) instead of tearing a thread down under it.
    for (const auto &[account, thread] : std::exchange(m_stopping, {})) {
        if (thread) {
            thread->wait();
            delete thread.data();
        }
    }
}

QString BackupModel::settingsPath()
{
    return AppModel::dataRoot() + u"/backup.json"_s;
}

// MARK: - Engine

void BackupModel::attach()
{
    Session *session = m_app->session();
    m_session = session;
    // The engine works for the backup's account (or, while backup is off, for imports into the account shown).
    const QString wanted = session && (!m_settings.enabled || m_settings.accountId.isEmpty() || m_settings.accountId == session->accountId())
                               ? session->accountId()
                               : QString();
    if (m_engine && m_engineAccount == wanted) {
        Q_EMIT settingsChanged();
        return;
    }
    detach();
    if (wanted.isEmpty()) {
        Q_EMIT settingsChanged();
        Q_EMIT statusChanged();
        return;
    }
    // An engine of this account that is still winding down works on the same ledger: it stops first.
    for (auto it = m_stopping.begin(); it != m_stopping.end();) {
        if (it->first == wanted && it->second)
            it->second->wait();
        it = it->second && it->second->isRunning() ? std::next(it) : m_stopping.erase(it);
    }
    m_engineAccount = wanted;
    m_engine = new backup::BackupEngine(session->databasePath(), session->connection(), session->features(),
                                        {AppModel::dataRoot(), AppModel::cacheRoot()});
    m_thread = new QThread;
    m_engine->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_engine, &QObject::deleteLater);
    connect(this, &BackupModel::engineSettings, m_engine, &backup::BackupEngine::updateSettings);
    connect(this, &BackupModel::engineFeatures, m_engine, &backup::BackupEngine::updateFeatures);
    connect(this, &BackupModel::enginePass, m_engine, [this, engine = m_engine](bool force) {
        // On the engine's thread; passes asked while one runs are folded into one.
        m_passQueued.store(false);
        engine->runPass(force);
    });
    connect(this, &BackupModel::engineImport, m_engine, &backup::BackupEngine::importFiles);
    connect(this, &BackupModel::engineForget, m_engine, &backup::BackupEngine::forgetSource);
    connect(this, &BackupModel::enginePrioritize, m_engine, &backup::BackupEngine::prioritize); // capture
    connect(m_engine, &backup::BackupEngine::statusChanged, this, &BackupModel::onStatus);
    connect(m_engine, &backup::BackupEngine::ledgerChanged, this, [this] {
        if (!m_listTimer.isActive())
            m_listTimer.start();
        m_layer->refresh(); // capture
    });
    connect(m_engine, &backup::BackupEngine::importProgress, this,
            [this](const QString &, int done, int total, const QString &name) {
                m_importProgressText =
                    tr("Importing %1 of %2: %3").arg(QLocale().toString(done + 1), QLocale().toString(total), name);
                Q_EMIT importChanged();
            });
    connect(m_engine, &backup::BackupEngine::importFinished, this, [this](const backup::ImportResult &result) {
        m_importRunning = false;
        m_importProgressText.clear();
        m_autoImporting.remove(result.deviceId);
        QStringList parts;
        if (result.uploaded > 0)
            parts << tr("%n photo(s) imported", "", result.uploaded);
        if (result.alreadyThere > 0)
            parts << tr("%n already on your Nextcloud", "", result.alreadyThere);
        if (result.failed > 0)
            parts << tr("%n failed", "", result.failed);
        if (result.deleted > 0)
            parts << tr("%n deleted from the device", "", result.deleted);
        if (result.keptUnverified > 0)
            parts << tr("%n kept on the device because the server copy could not be verified", "",
                        result.keptUnverified);
        if (result.trashFailed > 0)
            parts << tr("%n kept on the device because it could not be moved to the trash", "", result.trashFailed);
        if (!result.error.isEmpty())
            parts << result.error;
        Q_EMIT message(parts.isEmpty() ? tr("Nothing to import.") : parts.join(u" · "_s));
        Q_EMIT importChanged();
        if (result.deviceId == m_importDevice.id && !m_importItems.empty())
            scanImport();
    });
    if (session) {
        connect(session, &Session::featuresChanged, this, [this] {
            if (m_session)
                Q_EMIT engineFeatures(m_session->features());
            Q_EMIT settingsChanged();
        });
    }
    m_thread->setObjectName(u"Backup"_s);
    m_thread->start(QThread::LowPriority);
    apply();
    updatePause();
    requestPass();
    refreshLists();
    Q_EMIT settingsChanged();
}

void BackupModel::detach()
{
    cancelFreeUp(); // it works for the account that is going away
    stopEngine();
    m_engine = nullptr;
    m_engineAccount.clear();
    m_passQueued.store(false);
    if (m_layer)
        configureLayer(); // capture
}

void BackupModel::stopEngine()
{
    if (m_engine) {
        m_engine->cancel();
        // No new work for it: the next engine gets the model's requests.
        disconnect(this, nullptr, m_engine, nullptr);
    }
    QThread *thread = std::exchange(m_thread, nullptr);
    if (!thread)
        return;
    // The thread ends once the cancelled call returns (the engine is deleted with it); never reused for another
    // engine.
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->quit();
    m_stopping.append({m_engineAccount, thread});
}

void BackupModel::apply()
{
    if (m_engine)
        Q_EMIT engineSettings(m_settings);
    QStringList roots;
    if (m_settings.enabled && accountShown()) {
        for (const auto &source : m_settings.sources) {
            if (source.enabled)
                roots.append(source.path);
        }
    }
    m_watcher->setRoots(roots, {AppModel::dataRoot(), AppModel::cacheRoot()});
    configureLayer();
}

// MARK: - Free up space (capture, SPEC-2026-11-27 §8.1.6)

bool BackupModel::canFreeUp() const
{
    return std::any_of(m_settings.sources.begin(), m_settings.sources.end(), [](const auto &s) { return s.mayCleanUp; }) ||
           !m_devices->devices().empty();
}

void BackupModel::prepareFreeUp()
{
    if (!m_session || m_freeUpBusy)
        return;
    QHash<QString, QString> roots;
    QVariantList sources;
    for (const auto &source : m_settings.sources) {
        if (source.mayCleanUp) {
            roots.insert(source.id, source.path);
            sources.append(source.label.isEmpty() ? QDir::toNativeSeparators(source.path) : source.label);
        }
    }
    // Devices (SPEC §7.18) that are plugged in: their imports went through the same ledger.
    for (const auto &device : m_devices->devices()) {
        roots.insert(device.id, device.rootPath);
        sources.append(device.label);
    }
    m_freeUpBusy = true;
    m_freeUpPlan = {{u"loading"_s, true}, {u"sources"_s, sources}};
    Q_EMIT freeUpChanged();
    const QString databasePath = m_session->databasePath();
    QtConcurrent::run([databasePath, roots] {
        return std::make_shared<const backup::CaptureFreeUp::Plan>(
            backup::CaptureFreeUp::plan(backup::CaptureFreeUp::doneRows(databasePath, roots.keys()), roots, now()));
    }).then(this, [this, sources](std::shared_ptr<const backup::CaptureFreeUp::Plan> plan) {
        m_freeUpBusy = false;
        m_freeUpData = plan;
        m_freeUpPlan = {{u"loading"_s, false},
                        {u"sources"_s, sources},
                        {u"count"_s, plan->count},
                        {u"bytes"_s, double(plan->bytes)},
                        {u"recentCount"_s, plan->recentCount},
                        {u"recentBytes"_s, double(plan->recentBytes)},
                        {u"olderCount"_s, plan->count - plan->recentCount},
                        {u"olderBytes"_s, double(plan->bytes - plan->recentBytes)}};
        Q_EMIT freeUpChanged();
    });
}

void BackupModel::freeUp(bool includeRecent)
{
    const auto plan = std::static_pointer_cast<const backup::CaptureFreeUp::Plan>(m_freeUpData);
    if (!m_session || m_freeUpBusy || !plan)
        return;
    m_freeUpBusy = true;
    Q_EMIT freeUpChanged();
    const auto connection = m_session->connection();
    const auto features = m_session->features();
    m_freeUpCancel = std::make_shared<net::CancelToken>();
    QtConcurrent::run([plan, includeRecent, connection, features, cancel = m_freeUpCancel] {
        return backup::CaptureFreeUp::run(*plan, includeRecent, connection, cancel, {}, features);
    }).then(this, [this](const backup::CaptureFreeUp::Result &result) {
        m_freeUpBusy = false;
        m_freeUpCancel.reset();
        m_freeUpData.reset();
        m_freeUpPlan.clear();
        QStringList parts;
        parts << tr("%n photo(s) moved to the trash", "", result.removed) +
                     (result.removed > 0 ? u" ("_s + QLocale().formattedDataSize(result.bytes) + u')' : QString());
        if (result.notVerified > 0)
            parts << tr("%n kept because the server copy could not be verified", "", result.notVerified);
        if (result.failed > 0)
            parts << tr("%n could not be moved to the trash", "", result.failed);
        if (result.cancelled)
            parts << tr("Stopped");
        if (!result.error.isEmpty())
            parts << result.error;
        Q_EMIT freeUpChanged();
        Q_EMIT freeUpFinished(parts.join(u" · "_s));
        Q_EMIT message(parts.join(u" · "_s));
    });
}

void BackupModel::cancelFreeUp()
{
    if (m_freeUpCancel)
        m_freeUpCancel->cancel();
}

// MARK: - Backup you can see (capture, SPEC §7.17.5)

void BackupModel::configureLayer()
{
    m_layer->configure(m_session ? m_session->databasePath() : QString(), m_settings, m_engine && accountShown());
}

QObject *BackupModel::library() const
{
    return m_layer;
}

int BackupModel::backUpSelection(const QVariantList &fileIds)
{
    const QStringList keys = m_layer->keysFor(fileIds);
    if (keys.isEmpty() || !m_engine || !m_settings.enabled)
        return 0;
    Q_EMIT enginePrioritize(keys);
    m_pausedUntil = 0; // the user's request overrides their own pause, not the network's
    m_resumeTimer.stop();
    updatePause();
    requestPass(true);
    return int(keys.size());
}

void BackupModel::save()
{
    if (!m_settings.save(settingsPath()))
        qCWarning(lcBackupModel) << "backup settings could not be saved";
    apply();
    Q_EMIT settingsChanged();
}

void BackupModel::requestPass(bool force)
{
    if (!m_engine || !m_settings.enabled || !accountShown())
        return;
    if (m_passQueued.exchange(true) && !force)
        return;
    Q_EMIT enginePass(force);
}

void BackupModel::updatePause()
{
    QString reason;
    if (m_pausedUntil > now()) {
        const auto until = QDateTime::fromSecsSinceEpoch(qint64(m_pausedUntil));
        reason = until.date() == QDate::currentDate() ? tr("Paused until %1").arg(QLocale().toString(until.time(), QLocale::ShortFormat))
                                                      : tr("Paused until tomorrow");
    } else if (!m_conditions->isOnline()) {
        reason = tr("Waiting for a network connection");
    } else if (m_settings.pauseOnMetered && m_conditions->isMetered()) {
        reason = tr("Paused on a metered connection");
    } else if (m_settings.pauseOnBattery && m_conditions->isOnBattery()) {
        reason = tr("Paused on battery");
    }
    const bool wasPaused = !m_pauseReason.isEmpty();
    m_pauseReason = reason;
    if (m_engine)
        m_engine->setPaused(!reason.isEmpty(), reason);
    if (wasPaused && reason.isEmpty())
        requestPass();
    Q_EMIT statusChanged();
}

void BackupModel::onStatus(const BackupStatus &status)
{
    const bool finished = m_status.isRunning() && !status.isRunning();
    m_status = status;
    m_layer->setUploading(status.phase == Phase::Uploading ? status.currentPath : QString()); // capture
    if (status.retryIn > 0)
        m_retry.start(status.retryIn * 1000);
    if (finished && !m_listTimer.isActive())
        m_listTimer.start();
    Q_EMIT statusChanged();
}

// MARK: - Settings

QString BackupModel::accountName() const
{
    if (m_session && m_session->accountId() == m_settings.accountId)
        return m_session->displayName() + u" · "_s + m_session->host();
    if (m_settings.accountId.isEmpty())
        return m_session ? m_session->displayName() + u" · "_s + m_session->host() : QString();
    // "<user> <server>"
    return m_settings.accountId.section(u' ', 0, 0) + u" · "_s + QUrl(m_settings.accountId.section(u' ', 1)).host();
}

bool BackupModel::accountShown() const
{
    return m_session && (m_settings.accountId.isEmpty() || m_settings.accountId == m_session->accountId());
}

QStringList BackupModel::timelineFolders() const
{
    if (!m_session)
        return {u"/Photos"_s};
    return m_session->features().userConfig.photosSourceFolders;
}

bool BackupModel::folderInTimeline() const
{
    const QString folder = m_settings.folder;
    for (const auto &root : timelineFolders()) {
        if (root == u"/" || folder == root || folder.startsWith(root.endsWith(u'/') ? root : root + u'/'))
            return true;
    }
    return false;
}

void BackupModel::addTimelineFolder()
{
    // The timeline folders are the Photos app's user config on the server (Apple §7.25); the Settings page links there.
    if (m_session)
        QDesktopServices::openUrl(QUrl(m_session->serverUrl() + u"/index.php/apps/photos/"_s));
}

QString BackupModel::examplePath() const
{
    const double sample = double(QDateTime(QDate(2026, 5, 1), QTime(12, 30, 45)).toSecsSinceEpoch());
    return backup::BackupNaming::folder(m_settings.folder, m_settings.subfolders, sample) + u'/' +
           backup::BackupNaming::fileName(u"IMG_1234.JPG"_s, u"jpg"_s, false, sample, m_settings.naming);
}

QVariantList BackupModel::sources() const
{
    const QStringList syncFolders = backup::DesktopClient::syncFolders();
    QVariantList list;
    for (const auto &source : m_settings.sources) {
        list.append(QVariantMap{{u"id"_s, source.id},
                                {u"path"_s, QDir::toNativeSeparators(source.path)},
                                {u"label"_s, source.label},
                                {u"enabled"_s, source.enabled},
                                {u"allowOnlineOnly"_s, source.allowOnlineOnly},
                                {u"mayCleanUp"_s, source.mayCleanUp},
                                {u"exists"_s, QFileInfo(source.path).isDir()}});
    }
    return list;
}

QVariantList BackupModel::suggestedFolders() const
{
    QVariantList list;
    for (const auto &folder : backup::LocalFiles::suggestedFolders()) {
        list.append(QVariantMap{{u"path"_s, QDir::toNativeSeparators(folder.path)},
                                {u"url"_s, QUrl::fromLocalFile(folder.path)},
                                {u"label"_s, folder.label},
                                {u"selectedByDefault"_s, folder.selectedByDefault}});
    }
    return list;
}

bool BackupModel::hasExiv2() const
{
    return backup::MediaInfo::hasExiv2();
}

void BackupModel::setEnabled(bool on)
{
    if (on == m_settings.enabled || (on && m_disabledByPolicy))
        return;
    m_settings.enabled = on;
    if (on) {
        if (m_settings.accountId.isEmpty() && m_session)
            m_settings.accountId = m_session->accountId();
        if (m_session && m_settings.folder == u"/Photos" && !m_session->features().userConfig.photosLocation.isEmpty())
            m_settings.folder = m_session->features().userConfig.photosLocation;
        if (m_settings.sources.isEmpty()) {
            for (const auto &folder : backup::LocalFiles::suggestedFolders()) {
                if (folder.selectedByDefault)
                    addSource(QUrl::fromLocalFile(folder.path));
            }
        }
        m_settings.keepRunning = true;
#ifndef Q_OS_MACOS
        // Start at login: on once backup is turned on (SPEC §4.4); the Mac build is for development and leaves it off.
        if (!m_settings.startAtLogin) {
            m_settings.startAtLogin = true;
            Q_EMIT startAtLoginChanged(true);
        }
#endif
    } else {
        m_status = {};
        m_status.phase = Phase::Off;
    }
    save();
    attach();
    if (on)
        requestPass(true);
    Q_EMIT statusChanged();
}

void BackupModel::setOption(const QString &key, const QVariant &value)
{
    auto &s = m_settings;
    if (key == u"folder") {
        QString folder = value.toString().trimmed();
        if (!folder.startsWith(u'/'))
            folder.prepend(u'/');
        while (folder.size() > 1 && folder.endsWith(u'/'))
            folder.chop(1);
        s.folder = folder;
    } else if (key == u"subfolders") {
        s.subfolders = backup::subfoldersFromString(value.toString());
    } else if (key == u"naming") {
        s.naming.style = value.toString() == u"filesApp" ? backup::Naming::Style::FilesApp : backup::Naming::Style::Original;
    } else if (key == u"typePrefix") {
        s.naming.typePrefix = value.toBool();
    } else if (key == u"photos") {
        s.photos = value.toBool();
    } else if (key == u"videos") {
        s.videos = value.toBool();
    } else if (key == u"showInLibrary") { // capture
        s.showInLibrary = value.toBool();
    } else if (key == u"uploadSidecars") {
        s.uploadSidecars = value.toBool();
    } else if (key == u"pauseOnMetered") {
        s.pauseOnMetered = value.toBool();
    } else if (key == u"pauseOnBattery") {
        s.pauseOnBattery = value.toBool();
    } else if (key == u"keepRunning") {
        s.keepRunning = value.toBool();
    } else if (key == u"startAtLogin") {
        s.startAtLogin = value.toBool();
        Q_EMIT startAtLoginChanged(s.startAtLogin);
    } else if (key == u"useShownAccount") {
        if (m_session)
            s.accountId = m_session->accountId();
    } else {
        qCWarning(lcBackupModel) << "unknown backup option" << key;
        return;
    }
    save();
    if (key == u"useShownAccount")
        attach();
    if (key == u"pauseOnMetered" || key == u"pauseOnBattery")
        updatePause();
    else if (key != u"keepRunning" && key != u"startAtLogin")
        requestPass();
}

QString BackupModel::addSource(const QUrl &folderUrl)
{
    const QString path = QDir::cleanPath(folderUrl.isLocalFile() ? folderUrl.toLocalFile() : folderUrl.toString());
    if (path.isEmpty() || !QFileInfo(path).isDir())
        return tr("This folder cannot be read.");
    // A folder the desktop client syncs is not ours to upload (SPEC §5.6). A folder that contains one is fine: the
    // synced part is listed as "Synced by the Nextcloud desktop client".
    for (const auto &sync : backup::DesktopClient::syncFolders()) {
        if (backup::LocalFiles::isWithin(path, sync)) {
            const QString text = tr("The Nextcloud desktop client already syncs this folder, so its photos reach your server "
                                    "without a backup. Choose another folder.");
            Q_EMIT message(text);
            return text;
        }
    }
    for (const QString &own : {AppModel::dataRoot(), AppModel::cacheRoot()}) {
        if (backup::LocalFiles::isWithin(path, own)) {
            const QString text = tr("This folder belongs to Nextcloud Photos itself.");
            Q_EMIT message(text);
            return text;
        }
    }
    backup::BackupSource source;
    source.path = path;
    source.id = backup::folderSourceId(path);
    source.label = QFileInfo(path).fileName();
    for (const auto &folder : backup::LocalFiles::suggestedFolders()) {
        if (folder.path == path)
            source.label = folder.label;
    }
    if (m_settings.source(source.id))
        return {};
    m_settings.sources.append(source);
    save();
    requestPass();
    return {};
}

void BackupModel::removeSource(const QString &sourceId)
{
    m_settings.sources.removeIf([&](const backup::BackupSource &s) { return s.id == sourceId; });
    save();
    if (m_engine)
        Q_EMIT engineForget(sourceId);
    if (!m_listTimer.isActive())
        m_listTimer.start();
}

void BackupModel::setSourceOption(const QString &sourceId, const QString &key, const QVariant &value)
{
    for (auto &source : m_settings.sources) {
        if (source.id != sourceId)
            continue;
        if (key == u"enabled")
            source.enabled = value.toBool();
        else if (key == u"allowOnlineOnly")
            source.allowOnlineOnly = value.toBool();
        else if (key == u"mayCleanUp")
            source.mayCleanUp = value.toBool();
    }
    save();
    requestPass();
}

// MARK: - Commands

void BackupModel::backUpNow()
{
    if (!m_settings.enabled)
        return;
    // The user's request overrides their own pause, not the network's.
    m_pausedUntil = 0;
    m_resumeTimer.stop();
    updatePause();
    requestPass(true);
}

void BackupModel::confirmFirstRun()
{
    m_settings.firstRunConfirmed = true;
    save();
    requestPass();
}

void BackupModel::pauseFor(int minutes)
{
    m_pausedUntil = now() + minutes * 60.0;
    m_resumeTimer.start(minutes * 60 * 1000);
    updatePause();
}

void BackupModel::pauseUntilTomorrow()
{
    const QDateTime tomorrow(QDate::currentDate().addDays(1), QTime(0, 0));
    m_pausedUntil = double(tomorrow.toSecsSinceEpoch());
    m_resumeTimer.start(int(std::max<qint64>(1000, QDateTime::currentDateTime().msecsTo(tomorrow))));
    updatePause();
}

void BackupModel::resume()
{
    m_pausedUntil = 0;
    m_resumeTimer.stop();
    updatePause();
    requestPass();
}

bool BackupModel::userPaused() const
{
    return m_pausedUntil > now();
}

void BackupModel::openLocalFolder(const QString &path)
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
}

// MARK: - Status texts

QString BackupModel::phase() const
{
    if (!m_settings.enabled)
        return u"off"_s;
    if (!accountShown())
        return u"otherAccount"_s;
    if (paused() && !m_status.isRunning())
        return u"paused"_s;
    switch (m_status.phase) {
    case Phase::Off: return u"off"_s;
    case Phase::Idle: return u"idle"_s;
    case Phase::Scanning: return u"scanning"_s;
    case Phase::Reconciling: return u"reconciling"_s;
    case Phase::AwaitingConfirmation: return u"confirm"_s;
    case Phase::Uploading: return u"uploading"_s;
    case Phase::Paused: return u"paused"_s;
    case Phase::UpToDate: return u"upToDate"_s;
    case Phase::Incomplete: return u"incomplete"_s;
    case Phase::Failed: return u"failed"_s;
    }
    return u"idle"_s;
}

QString BackupModel::stateText() const
{
    const QString p = phase();
    const auto &c = m_status.counts;
    if (p == u"off")
        return tr("Backup is off");
    if (p == u"otherAccount")
        return tr("Backup runs while %1 is shown").arg(accountName());
    if (p == u"paused")
        return m_pauseReason.isEmpty() ? (m_status.message.isEmpty() ? tr("Paused") : m_status.message) : m_pauseReason;
    if (p == u"scanning")
        return tr("Looking for new photos…");
    if (p == u"reconciling")
        return tr("Checking what is already on your server…");
    if (p == u"confirm")
        return tr("Ready to back up");
    if (p == u"uploading")
        return tr("Uploading %1 of %2")
            .arg(QLocale().toString(std::min(m_status.done + 1, std::max(1, m_status.total))),
                 QLocale().toString(std::max(1, m_status.total)));
    if (p == u"upToDate")
        return tr("Up to date");
    if (p == u"incomplete")
        return tr("%n item(s) could not be uploaded", "", c.failed);
    if (p == u"failed")
        return m_status.message.isEmpty() ? tr("Backup stopped") : m_status.message;
    const int waiting = c.pending + c.failed;
    return waiting > 0 ? tr("%n item(s) waiting", "", waiting) : tr("Up to date");
}

QString BackupModel::summaryText() const
{
    // Honest (Apple §21.1.2): only what the server confirmed counts.
    if (!m_settings.enabled)
        return {};
    const auto &c = m_status.counts;
    const int notBackedUp = c.pending + c.failed;
    if (m_status.phase == Phase::Scanning || m_status.phase == Phase::Reconciling)
        return tr("Checking backup…");
    if (m_status.phase == Phase::Uploading)
        return tr("Backing up · %n left", "", std::max(0, m_status.total - m_status.done));
    if (notBackedUp > 0)
        return tr("%n not backed up", "", notBackedUp);
    return tr("All backed up");
}

QString BackupModel::detailText() const
{
    const auto &c = m_status.counts;
    QStringList parts;
    if (c.uploaded > 0)
        parts << tr("%n uploaded", "", c.uploaded);
    const int found = c.matched - c.desktopClient;
    if (found > 0)
        parts << tr("%n already on your server", "", found);
    if (c.desktopClient > 0)
        parts << tr("%n synced by the desktop client", "", c.desktopClient);
    if (c.onlineOnly > 0)
        parts << tr("%n online only", "", c.onlineOnly);
    if (m_status.lastRun > 0)
        parts << tr("last checked %1").arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(m_status.lastRun)), QLocale::ShortFormat));
    return parts.join(u" · "_s);
}

double BackupModel::progress() const
{
    if (m_status.total <= 0)
        return 0;
    double fraction = double(m_status.done) / double(m_status.total);
    if (m_status.phase == Phase::Uploading && m_status.currentSize > 0)
        fraction += double(m_status.currentSent) / double(m_status.currentSize) / double(m_status.total);
    return std::clamp(fraction, 0.0, 1.0);
}

QVariantMap BackupModel::counts() const
{
    const auto &c = m_status.counts;
    return {{u"pending"_s, c.pending},       {u"uploaded"_s, c.uploaded},           {u"matched"_s, c.matched},
            {u"failed"_s, c.failed},         {u"skipped"_s, c.skipped},             {u"desktopClient"_s, c.desktopClient},
            {u"onlineOnly"_s, c.onlineOnly}, {u"pendingBytes"_s, double(c.pendingBytes)}};
}

// MARK: - Lists

QString BackupModel::localPath(const backup::LedgerEntry &entry) const
{
    if (const auto *source = m_settings.source(entry.sourceId))
        return QDir(source->path).filePath(entry.relativePath);
    const QString root = deviceSourceRoot(entry.sourceId);
    return root.isEmpty() ? QString() : QDir(root).filePath(entry.relativePath);
}

QString BackupModel::deviceSourceRoot(const QString &deviceId) const
{
    for (const auto &device : m_devices->devices()) {
        if (device.id == deviceId)
            return device.rootPath;
    }
    return {};
}

QVariantMap BackupModel::entryMap(const backup::LedgerEntry &e) const
{
    const QString path = localPath(e);
    return {{u"name"_s, e.name()},
            {u"path"_s, QDir::toNativeSeparators(path)},
            {u"url"_s, path.isEmpty() ? QString() : u"image://local/"_s + QString::fromLatin1(QUrl::toPercentEncoding(path, "/"))},
            {u"isVideo"_s, e.kind == MediaKind::Video},
            {u"size"_s, double(e.size)},
            {u"time"_s, e.captureTime.value_or(e.mtime)},
            {u"error"_s, e.lastError},
            {u"attempts"_s, e.attempts},
            {u"serverPath"_s, e.serverPath},
            {u"matchedBy"_s, e.matchedBy ? backup::toString(*e.matchedBy) : QString()}};
}

void BackupModel::refreshLists()
{
    if (!m_session || !m_engine) {
        m_waiting = m_failed = m_onlineOnly = m_desktopClient = m_recent = {};
        Q_EMIT listsChanged();
        return;
    }
    const QString databasePath = m_session->databasePath();
    QStringList sourceIds;
    for (const auto &source : m_settings.sources)
        sourceIds.append(source.id);
    const int generation = ++m_listGeneration;
    struct Lists
    {
        std::vector<backup::LedgerEntry> waiting, failed, onlineOnly, desktopClient, recent;
    };
    // Off the GUI thread, with a connection of its own.
    QtConcurrent::run([databasePath, sourceIds] {
        Lists lists;
        if (sourceIds.isEmpty())
            return lists;
        try {
            store::AccountStore store(databasePath, store::Database::Mode::ReadOnly);
            backup::BackupLedger ledger(store.db());
            lists.waiting = ledger.list(backup::LedgerState::Pending, 300, sourceIds);
            lists.failed = ledger.list(backup::LedgerState::Failed, 300, sourceIds);
            lists.onlineOnly = ledger.list(backup::LedgerState::Skipped, 300, sourceIds, backup::SkipReason::onlineOnly);
            lists.desktopClient = ledger.list(backup::LedgerState::Matched, 300, sourceIds, backup::toString(backup::MatchReason::DesktopClient));
            lists.recent = ledger.list(backup::LedgerState::Uploaded, 60, sourceIds);
        } catch (const store::SqlError &error) {
            qCWarning(lcBackupModel) << "backup lists:" << error.message();
        }
        return lists;
    }).then(this, [this, generation](const Lists &lists) {
        if (generation != m_listGeneration)
            return;
        auto convert = [this](const std::vector<backup::LedgerEntry> &entries) {
            QVariantList list;
            for (const auto &e : entries)
                list.append(entryMap(e));
            return list;
        };
        m_waiting = convert(lists.waiting);
        m_failed = convert(lists.failed);
        m_onlineOnly = convert(lists.onlineOnly);
        m_desktopClient = convert(lists.desktopClient);
        m_recent = convert(lists.recent);
        Q_EMIT listsChanged();
    });
}

// MARK: - Devices

QVariantList BackupModel::devices() const
{
    QVariantList list;
    for (const auto &device : m_devices->devices()) {
        list.append(QVariantMap{{u"id"_s, device.id},
                                {u"label"_s, device.label},
                                {u"isPhone"_s, device.isMtp()}, // capture: MTP/PTP
                                {u"root"_s, device.isMtp() ? tr("Camera or phone (MTP/PTP)") : QDir::toNativeSeparators(device.rootPath)},
                                {u"choice"_s, deviceChoice(device.id)}});
    }
    return list;
}

QString BackupModel::deviceChoice(const QString &deviceId) const
{
    const auto *known = m_settings.device(deviceId);
    return backup::toString(known ? known->choice : backup::DeviceChoice::Ask);
}

void BackupModel::setDeviceChoice(const QString &deviceId, const QString &choice)
{
    auto &known = m_settings.deviceEntry(deviceId);
    known.choice = backup::deviceChoiceFromString(choice);
    for (const auto &device : m_devices->devices()) {
        if (device.id == deviceId)
            known.label = device.label;
    }
    save();
    Q_EMIT devicesChanged();
}

void BackupModel::openImport(const QString &deviceId)
{
    const auto &list = m_devices->devices();
    const auto it = std::find_if(list.begin(), list.end(), [&](const backup::Device &d) { return d.id == deviceId; });
    if (it == list.end() && !list.empty() && deviceId.isEmpty())
        m_importDevice = list.front();
    else if (it != list.end())
        m_importDevice = *it;
    else
        return;
    m_importItems.clear();
    m_importSelection.clear();
    Q_EMIT importChanged();
    Q_EMIT showImportRequested();
    scanImport();
}

void BackupModel::rescanImport()
{
    scanImport();
}

void BackupModel::scanImport()
{
    if (m_importDevice.id.isEmpty() || !m_session)
        return;
    if (m_importCancel)
        m_importCancel->store(true);
    m_importCancel = std::make_shared<std::atomic<bool>>(false);
    m_importScanning = true;
    Q_EMIT importChanged();
    const auto device = m_importDevice;
    const QString databasePath = m_session->databasePath();
    const auto connection = m_session->connection();
    const auto features = m_session->features();
    const auto cancel = m_importCancel;
    QtConcurrent::run([device, databasePath, connection, features, cancel] {
        return backup::DeviceCatalog::scan(device, databasePath, connection, features, cancel.get());
    }).then(this, [this, device, cancel](const std::vector<backup::DeviceItem> &items) {
        if (cancel->load() || device.id != m_importDevice.id)
            return;
        m_importScanning = false;
        m_importItems = items;
        m_importSelection.clear();
        for (const auto &item : m_importItems) {
            if (item.mark == backup::DeviceItem::Mark::New)
                m_importSelection.insert(item.relativePath);
        }
        Q_EMIT importChanged();
        if (m_autoImporting.contains(device.id)) {
            const auto *known = m_settings.device(device.id);
            startImport(known ? known->folder : QString(), {}, known && known->deleteAfterUpload, {});
        }
    });
}

QVariantList BackupModel::importDays() const
{
    QVariantList days;
    QVariantList items;
    QString day;
    auto flush = [&] {
        if (items.isEmpty())
            return;
        const QDate date = QDate::fromString(day, Qt::ISODate);
        days.append(QVariantMap{{u"day"_s, day},
                                {u"title"_s, QLocale().toString(date, QLocale::LongFormat)},
                                {u"items"_s, items}});
        items.clear();
    };
    for (const auto &item : m_importItems) {
        if (item.day != day) {
            flush();
            day = item.day;
        }
        items.append(QVariantMap{
            {u"relativePath"_s, item.relativePath},
            {u"name"_s, item.name},
            {u"url"_s, m_importDevice.isMtp()
                           // capture: thumbnails of a camera or phone come from the device (MtpImageProvider)
                           ? u"image://mtp/"_s + QString::fromLatin1(QUrl::toPercentEncoding(m_importDevice.id)) + u'/' +
                                 QString::fromLatin1(QUrl::toPercentEncoding(item.relativePath, "/")) + u"?max=256&object="_s +
                                 QString::fromLatin1(QUrl::toPercentEncoding(item.objectId)) + u"&size="_s + QString::number(item.size)
                           : u"image://local/"_s + QString::fromLatin1(QUrl::toPercentEncoding(item.absolutePath, "/")) + u"?max=256"_s},
            {u"isVideo"_s, item.kind == MediaKind::Video},
            {u"mark"_s, backup::toString(item.mark)},
            {u"selected"_s, m_importSelection.contains(item.relativePath)},
            {u"size"_s, double(item.size)},
            {u"time"_s, item.captureTime}});
    }
    flush();
    return days;
}

int BackupModel::importNewCount() const
{
    return int(std::count_if(m_importItems.begin(), m_importItems.end(),
                             [](const backup::DeviceItem &i) { return i.mark == backup::DeviceItem::Mark::New; }));
}

void BackupModel::setImportSelected(const QString &relativePath, bool selected)
{
    if (selected)
        m_importSelection.insert(relativePath);
    else
        m_importSelection.remove(relativePath);
    Q_EMIT importChanged();
}

void BackupModel::selectImport(const QString &which)
{
    m_importSelection.clear();
    for (const auto &item : m_importItems) {
        if (which == u"all" || (which == u"new" && item.mark == backup::DeviceItem::Mark::New))
            m_importSelection.insert(item.relativePath);
    }
    Q_EMIT importChanged();
}

void BackupModel::startImport(const QString &folder, const QString &album, bool deleteAfterUploadWanted, const QString &remember)
{
    bool deleteAfterUpload = deleteAfterUploadWanted;
    if (!m_engine || m_importDevice.id.isEmpty() || m_importSelection.isEmpty())
        return;
    backup::ImportRequest request;
    request.deviceId = m_importDevice.id;
    request.root = m_importDevice.rootPath;
    for (const auto &item : m_importItems) {
        if (m_importSelection.contains(item.relativePath))
            request.relativePaths.append(item.relativePath);
    }
    if (m_importDevice.isMtp()) {
        // capture: files of a camera or phone go through a staging folder in the cache (SPEC §7.18).
        request.root = backup::MtpBackend::stagingPath(AppModel::cacheRoot() + u"/device-staging"_s, m_importDevice.id, {});
        request.mtpDevice = backup::DeviceWatcher::mtpDevice(m_importDevice);
        for (const auto &item : m_importItems) {
            if (m_importSelection.contains(item.relativePath))
                request.mtpFiles.push_back({item.relativePath, item.size, item.mtime, item.objectId});
        }
        deleteAfterUpload = false;
    }
    request.folder = folder.trimmed().isEmpty() ? m_settings.folder : folder.trimmed();
    request.albumName = album;
    request.deleteAfterUpload = deleteAfterUpload;
    auto &known = m_settings.deviceEntry(m_importDevice.id);
    known.label = m_importDevice.label;
    known.folder = folder.trimmed();
    known.deleteAfterUpload = deleteAfterUpload;
    if (!remember.isEmpty())
        known.choice = backup::deviceChoiceFromString(remember);
    save();
    m_importRunning = true;
    m_importProgressText = tr("Preparing the import…");
    Q_EMIT importChanged();
    Q_EMIT engineImport(request);
}

void BackupModel::closeImport()
{
    if (m_importCancel)
        m_importCancel->store(true);
    if (!m_importRunning) {
        m_importItems.clear();
        m_importSelection.clear();
    }
    m_importScanning = false;
    Q_EMIT importChanged();
}

} // namespace ncp::core
