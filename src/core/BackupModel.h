// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Backup and device import for the UI (SPEC-2026-11-27 §8.1–§8.3; QML singleton `Backup`): settings and sources, the
// engine's thread and status, the lists of the Backup page, pause conditions, devices and the Import window, and what
// the tray shows. The engine runs for the backup's account while that account is the one shown (one session at a time,
// §4.4). Ported in spirit from photos-apple: PhotosCore/BackupModel.swift.

#pragma once

#include "backup/BackupEngine.h"
#include "backup/BackupSettings.h"
#include "backup/DeviceImport.h"

#include <QObject>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QVariant>

#include <atomic>
#include <memory>

namespace ncp::backup {
class FolderWatcher;
class SystemConditions;
}

namespace ncp::core {

class AppModel;
class CaptureLocalLayer; // capture
class Session;

class BackupModel : public QObject
{
    Q_OBJECT
    // Settings
    Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
    /// server-verify: the policy `disable_backup` (SPEC §5.1.9) keeps backup off.
    Q_PROPERTY(bool disabledByPolicy READ disabledByPolicy CONSTANT)
    Q_PROPERTY(QString accountId READ accountId NOTIFY settingsChanged)
    Q_PROPERTY(QString accountName READ accountName NOTIFY settingsChanged)
    Q_PROPERTY(bool accountShown READ accountShown NOTIFY settingsChanged)
    Q_PROPERTY(QString folder READ folder NOTIFY settingsChanged)
    Q_PROPERTY(bool folderInTimeline READ folderInTimeline NOTIFY settingsChanged)
    Q_PROPERTY(QStringList timelineFolders READ timelineFolders NOTIFY settingsChanged)
    Q_PROPERTY(QString subfolders READ subfolders NOTIFY settingsChanged)
    Q_PROPERTY(QString naming READ naming NOTIFY settingsChanged)
    Q_PROPERTY(bool typePrefix READ typePrefix NOTIFY settingsChanged)
    Q_PROPERTY(bool photos READ photos NOTIFY settingsChanged)
    Q_PROPERTY(bool videos READ videos NOTIFY settingsChanged)
    Q_PROPERTY(bool uploadSidecars READ uploadSidecars NOTIFY settingsChanged)
    Q_PROPERTY(bool pauseOnMetered READ pauseOnMetered NOTIFY settingsChanged)
    Q_PROPERTY(bool pauseOnBattery READ pauseOnBattery NOTIFY settingsChanged)
    Q_PROPERTY(bool keepRunning READ keepRunning NOTIFY settingsChanged)
    Q_PROPERTY(bool startAtLogin READ startAtLogin NOTIFY settingsChanged)
    Q_PROPERTY(QString examplePath READ examplePath NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList sources READ sources NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList suggestedFolders READ suggestedFolders CONSTANT)
    Q_PROPERTY(bool hasExiv2 READ hasExiv2 CONSTANT)
    // Status
    Q_PROPERTY(QString phase READ phase NOTIFY statusChanged)
    Q_PROPERTY(QString stateText READ stateText NOTIFY statusChanged)
    Q_PROPERTY(QString summaryText READ summaryText NOTIFY statusChanged)
    Q_PROPERTY(QString detailText READ detailText NOTIFY statusChanged)
    Q_PROPERTY(bool running READ running NOTIFY statusChanged)
    Q_PROPERTY(double progress READ progress NOTIFY statusChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY statusChanged)
    Q_PROPERTY(QString currentPath READ currentPath NOTIFY statusChanged)
    Q_PROPERTY(bool awaitingConfirmation READ awaitingConfirmation NOTIFY statusChanged)
    Q_PROPERTY(int alreadyOnServer READ alreadyOnServer NOTIFY statusChanged)
    Q_PROPERTY(int willUpload READ willUpload NOTIFY statusChanged)
    Q_PROPERTY(QVariantMap counts READ counts NOTIFY statusChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY statusChanged)
    Q_PROPERTY(bool userPaused READ userPaused NOTIFY statusChanged)
    Q_PROPERTY(QString pauseReason READ pauseReason NOTIFY statusChanged)
    Q_PROPERTY(bool keepRunningInBackground READ keepRunningInBackground NOTIFY settingsChanged)
    // Lists of the Backup page
    Q_PROPERTY(QVariantList waiting READ waiting NOTIFY listsChanged)
    Q_PROPERTY(QVariantList failed READ failed NOTIFY listsChanged)
    Q_PROPERTY(QVariantList onlineOnly READ onlineOnly NOTIFY listsChanged)
    Q_PROPERTY(QVariantList desktopClient READ desktopClient NOTIFY listsChanged)
    Q_PROPERTY(QVariantList recent READ recent NOTIFY listsChanged)
    // Devices
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QString importDeviceId READ importDeviceId NOTIFY importChanged)
    Q_PROPERTY(QString importDeviceLabel READ importDeviceLabel NOTIFY importChanged)
    Q_PROPERTY(bool importScanning READ importScanning NOTIFY importChanged)
    Q_PROPERTY(bool importRunning READ importRunning NOTIFY importChanged)
    Q_PROPERTY(QString importProgressText READ importProgressText NOTIFY importChanged)
    Q_PROPERTY(QVariantList importDays READ importDays NOTIFY importChanged)
    Q_PROPERTY(int importNewCount READ importNewCount NOTIFY importChanged)
    Q_PROPERTY(int importTotalCount READ importTotalCount NOTIFY importChanged)
    // capture: backup you can see (SPEC §7.17.5)
    Q_PROPERTY(bool showInLibrary READ showInLibrary NOTIFY settingsChanged)
    Q_PROPERTY(QObject *library READ library CONSTANT)
    // capture: free up space (SPEC-2026-11-27 §8.1.6)
    Q_PROPERTY(QVariantMap freeUpPlan READ freeUpPlan NOTIFY freeUpChanged)
    Q_PROPERTY(bool freeUpBusy READ freeUpBusy NOTIFY freeUpChanged)
    Q_PROPERTY(bool canFreeUp READ canFreeUp NOTIFY settingsChanged)
    // capture: the device of the Import window is a camera or phone over MTP/PTP (no "delete after upload")
    Q_PROPERTY(bool importIsPhone READ importIsPhone NOTIFY importChanged)

public:
    explicit BackupModel(AppModel *app, QObject *parent = nullptr);
    ~BackupModel() override;

    bool enabled() const { return m_settings.enabled; }
    bool disabledByPolicy() const { return m_disabledByPolicy; }
    QString accountId() const { return m_settings.accountId; }
    QString accountName() const;
    bool accountShown() const;
    QString folder() const { return m_settings.folder; }
    bool folderInTimeline() const;
    QStringList timelineFolders() const;
    QString subfolders() const { return backup::toString(m_settings.subfolders); }
    QString naming() const { return m_settings.naming.style == backup::Naming::Style::Original ? QStringLiteral("original") : QStringLiteral("filesApp"); }
    bool typePrefix() const { return m_settings.naming.typePrefix; }
    bool photos() const { return m_settings.photos; }
    bool videos() const { return m_settings.videos; }
    bool uploadSidecars() const { return m_settings.uploadSidecars; }
    bool pauseOnMetered() const { return m_settings.pauseOnMetered; }
    bool pauseOnBattery() const { return m_settings.pauseOnBattery; }
    bool keepRunning() const { return m_settings.keepRunning; }
    bool startAtLogin() const { return m_settings.startAtLogin; }
    QString examplePath() const;
    QVariantList sources() const;
    QVariantList suggestedFolders() const;
    bool hasExiv2() const;

    QString phase() const;
    QString stateText() const;
    QString summaryText() const;
    QString detailText() const;
    bool running() const { return m_status.isRunning(); }
    double progress() const;
    QString currentName() const { return m_status.currentName; }
    QString currentPath() const { return m_status.currentPath; }
    bool awaitingConfirmation() const { return m_status.phase == backup::BackupStatus::Phase::AwaitingConfirmation; }
    int alreadyOnServer() const { return m_status.alreadyOnServer; }
    int willUpload() const { return m_status.willUpload; }
    QVariantMap counts() const;
    bool paused() const { return !m_pauseReason.isEmpty(); }
    bool userPaused() const;
    QString pauseReason() const { return m_pauseReason; }
    bool keepRunningInBackground() const { return m_settings.enabled && m_settings.keepRunning; }

    QVariantList waiting() const { return m_waiting; }
    QVariantList failed() const { return m_failed; }
    QVariantList onlineOnly() const { return m_onlineOnly; }
    QVariantList desktopClient() const { return m_desktopClient; }
    QVariantList recent() const { return m_recent; }

    QVariantList devices() const;
    QString importDeviceId() const { return m_importDevice.id; }
    QString importDeviceLabel() const { return m_importDevice.label; }
    bool importScanning() const { return m_importScanning; }
    bool importRunning() const { return m_importRunning; }
    QString importProgressText() const { return m_importProgressText; }
    QVariantList importDays() const;
    int importNewCount() const;
    int importTotalCount() const { return int(m_importItems.size()); }

    /// The settings file (`backup.json` in the app's data folder).
    static QString settingsPath();

    // capture: backup you can see (SPEC §7.17.5)
    bool showInLibrary() const { return m_settings.showInLibrary; }
    QObject *library() const;
    /// "Back Up Now" on a selection of the Library: its local photos go first, failed ones at once.
    Q_INVOKABLE int backUpSelection(const QVariantList &fileIds);

    // capture: free up space (SPEC-2026-11-27 §8.1.6)
    QVariantMap freeUpPlan() const { return m_freeUpPlan; }
    bool freeUpBusy() const { return m_freeUpBusy; }
    /// A watched folder may be cleaned up, or a device is plugged in.
    bool canFreeUp() const;
    bool importIsPhone() const { return m_importDevice.isMtp(); }
    /// Works out what may go (`freeUpPlan`: count, bytes, recentCount, recentBytes, olderCount, olderBytes, sources).
    Q_INVOKABLE void prepareFreeUp();
    /// Verifies on the server and moves the files to the trash; `freeUpFinished` with what happened.
    Q_INVOKABLE void freeUp(bool includeRecent);
    /// Stops a running free up after the file it is at (files already in the trash stay there).
    Q_INVOKABLE void cancelFreeUp();

    // Setup and options
    Q_INVOKABLE void setEnabled(bool on);
    Q_INVOKABLE void setOption(const QString &key, const QVariant &value);
    Q_INVOKABLE QString addSource(const QUrl &folder);
    Q_INVOKABLE void removeSource(const QString &sourceId);
    Q_INVOKABLE void setSourceOption(const QString &sourceId, const QString &key, const QVariant &value);
    Q_INVOKABLE void addTimelineFolder();
    // Commands
    Q_INVOKABLE void backUpNow();
    Q_INVOKABLE void confirmFirstRun();
    Q_INVOKABLE void pauseFor(int minutes);
    Q_INVOKABLE void pauseUntilTomorrow();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void openLocalFolder(const QString &path);
    // Devices
    Q_INVOKABLE void openImport(const QString &deviceId);
    Q_INVOKABLE void rescanImport();
    Q_INVOKABLE void setImportSelected(const QString &relativePath, bool selected);
    Q_INVOKABLE void selectImport(const QString &which);
    Q_INVOKABLE void startImport(const QString &folder, const QString &album, bool deleteAfterUpload, const QString &remember);
    Q_INVOKABLE void closeImport();
    Q_INVOKABLE void setDeviceChoice(const QString &deviceId, const QString &choice);
    Q_INVOKABLE QString deviceChoice(const QString &deviceId) const;

Q_SIGNALS:
    void settingsChanged();
    void statusChanged();
    void listsChanged();
    void devicesChanged();
    void importChanged();
    /// A device was plugged in and its choice is "Ask" (the window offers the Import window).
    void deviceAppeared(const QString &deviceId, const QString &label);
    void message(const QString &text);
    /// For the tray and the window.
    void startAtLoginChanged(bool on);
    void showImportRequested();
    void freeUpChanged(); // capture
    void freeUpFinished(const QString &text); // capture
    // To the engine
    void engineSettings(const ncp::backup::BackupSettings &settings);
    void engineFeatures(const ncp::ServerFeatures &features);
    void enginePass(bool force);
    void engineImport(const ncp::backup::ImportRequest &request);
    void engineForget(const QString &sourceId);
    void enginePrioritize(const QStringList &keys); // capture

private:
    void attach();
    void detach();
    void save();
    void apply();
    void requestPass(bool force = false);
    void updatePause();
    void onStatus(const backup::BackupStatus &status);
    void refreshLists();
    void scanImport();
    QString deviceSourceRoot(const QString &deviceId) const;
    QVariantMap entryMap(const backup::LedgerEntry &entry) const;
    QString localPath(const backup::LedgerEntry &entry) const;

    AppModel *m_app;
    QPointer<Session> m_session;
    backup::BackupSettings m_settings;
    /// The engine's own thread; a new engine always gets a new one (SPEC §4.4: one backup thread).
    QThread *m_thread = nullptr;
    backup::BackupEngine *m_engine = nullptr;
    QString m_engineAccount;
    /// Threads of engines that were cancelled and are winding down (account → thread); waited for before an engine
    /// of the same account starts, and on quit.
    QList<std::pair<QString, QPointer<QThread>>> m_stopping;
    /// Stops the engine: cancels it and lets its thread finish (in `m_stopping` until it has).
    void stopEngine();
    backup::BackupStatus m_status;
    backup::SystemConditions *m_conditions = nullptr;
    backup::FolderWatcher *m_watcher = nullptr;
    backup::DeviceWatcher *m_devices = nullptr;
    QTimer m_periodic;
    QTimer m_retry;
    QTimer m_listTimer;
    QTimer m_resumeTimer;
    double m_pausedUntil = 0;
    QString m_pauseReason;
    std::atomic<bool> m_passQueued{false};

    QVariantList m_waiting, m_failed, m_onlineOnly, m_desktopClient, m_recent;
    std::atomic<int> m_listGeneration{0};

    backup::Device m_importDevice;
    std::vector<backup::DeviceItem> m_importItems;
    QSet<QString> m_importSelection;
    bool m_importScanning = false;
    bool m_importRunning = false;
    QString m_importProgressText;
    std::shared_ptr<std::atomic<bool>> m_importCancel;
    QSet<QString> m_autoImporting;
    CaptureLocalLayer *m_layer = nullptr; // capture
    // capture: free up space
    QVariantMap m_freeUpPlan;
    bool m_freeUpBusy = false;
    bool m_disabledByPolicy = false; // server-verify
    std::shared_ptr<const void> m_freeUpData;
    net::CancelTokenPtr m_freeUpCancel;
    void configureLayer(); // capture
};

} // namespace ncp::core
