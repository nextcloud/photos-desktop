// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Backup options and sources (SPEC §7.17.1, §7.17.2, §7.18), kept as JSON in the app's data folder. Older files keep
// the defaults of options they do not have. Ported in spirit from photos-apple: PhotosBackup/BackupSettings.swift.

#pragma once

#include "BackupNaming.h"

#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>

namespace ncp::backup {

/// A watched folder (SPEC §7.17.1).
struct BackupSource
{
    /// Stable id: the folder's path and its volume (`folder:<hash>`), or a device's serial (`device:<id>`).
    QString id;
    QString path;
    /// What the user sees ("Camera Roll", the folder's name).
    QString label;
    bool enabled = true;
    /// "Download online-only files to back them up" (OneDrive, iCloud placeholders); off by default.
    bool allowOnlineOnly = false;
    /// "May be cleaned up" (Free up space, §8.1.6).
    bool mayCleanUp = false;

    QJsonObject toJson() const;
    static BackupSource fromJson(const QJsonObject &json);
    bool operator==(const BackupSource &) const = default;
};

/// What to do when a device is plugged in (SPEC §7.18), remembered per device.
enum class DeviceChoice { Ask, AlwaysImport, Ignore };
QString toString(DeviceChoice choice);
DeviceChoice deviceChoiceFromString(const QString &text);

struct KnownDevice
{
    QString id;
    QString label;
    DeviceChoice choice = DeviceChoice::Ask;
    /// Destination below the backup folder's base (empty: the backup's folder).
    QString folder;
    bool deleteAfterUpload = false;
    bool operator==(const KnownDevice &) const = default;
};

struct BackupSettings
{
    bool enabled = false;
    /// The account's id (`<user> <server>`).
    QString accountId;
    /// Destination folder (`photosLocation` by default); must be one the timeline shows.
    QString folder = QStringLiteral("/Photos");
    Subfolders subfolders = Subfolders::YearMonth;
    Naming naming;
    bool photos = true;
    bool videos = true;
    /// Only files captured on or after this time (Unix seconds); nothing = everything.
    std::optional<double> since;
    /// Upload `.xmp` / `.aae` sidecars next to their photo.
    bool uploadSidecars = false;
    bool pauseOnMetered = true;
    bool pauseOnBattery = false;
    /// Keep running in the tray when the window is closed (default on once backup is on, SPEC §4.4).
    bool keepRunning = true;
    bool startAtLogin = false;
    /// capture: photos that are not backed up yet stand in the Library with a badge (SPEC §7.17.5); older files keep it
    /// on.
    bool showInLibrary = true;
    /// The user saw the first-run summary and started the uploads.
    bool firstRunConfirmed = false;
    QList<BackupSource> sources;
    QList<KnownDevice> devices;

    QJsonObject toJson() const;
    static BackupSettings fromJson(const QJsonObject &json);
    static BackupSettings load(const QString &path);
    bool save(const QString &path) const;

    const BackupSource *source(const QString &id) const;
    const KnownDevice *device(const QString &id) const;
    KnownDevice &deviceEntry(const QString &id);
    bool operator==(const BackupSettings &) const = default;
};

/// The id of a watched folder: its canonical path and the volume it is on.
QString folderSourceId(const QString &path);

} // namespace ncp::backup
