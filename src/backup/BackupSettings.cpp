// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "BackupSettings.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStorageInfo>

using namespace Qt::StringLiterals;

namespace ncp::backup {

QJsonObject BackupSource::toJson() const
{
    return {{u"id"_s, id},
            {u"path"_s, path},
            {u"label"_s, label},
            {u"enabled"_s, enabled},
            {u"allowOnlineOnly"_s, allowOnlineOnly},
            {u"mayCleanUp"_s, mayCleanUp}};
}

BackupSource BackupSource::fromJson(const QJsonObject &json)
{
    BackupSource source;
    source.path = json.value(u"path"_s).toString();
    source.id = json.value(u"id"_s).toString();
    if (source.id.isEmpty() && !source.path.isEmpty())
        source.id = folderSourceId(source.path);
    source.label = json.value(u"label"_s).toString(QFileInfo(source.path).fileName());
    source.enabled = json.value(u"enabled"_s).toBool(true);
    source.allowOnlineOnly = json.value(u"allowOnlineOnly"_s).toBool(false);
    source.mayCleanUp = json.value(u"mayCleanUp"_s).toBool(false);
    return source;
}

QString toString(DeviceChoice choice)
{
    switch (choice) {
    case DeviceChoice::Ask: return u"ask"_s;
    case DeviceChoice::AlwaysImport: return u"always"_s;
    case DeviceChoice::Ignore: return u"ignore"_s;
    }
    return u"ask"_s;
}

DeviceChoice deviceChoiceFromString(const QString &text)
{
    if (text == u"always")
        return DeviceChoice::AlwaysImport;
    if (text == u"ignore")
        return DeviceChoice::Ignore;
    return DeviceChoice::Ask;
}

QJsonObject BackupSettings::toJson() const
{
    QJsonArray sourceArray;
    for (const auto &s : sources)
        sourceArray.append(s.toJson());
    QJsonArray deviceArray;
    for (const auto &d : devices) {
        deviceArray.append(QJsonObject{{u"id"_s, d.id},
                                       {u"label"_s, d.label},
                                       {u"choice"_s, toString(d.choice)},
                                       {u"folder"_s, d.folder},
                                       {u"deleteAfterUpload"_s, d.deleteAfterUpload}});
    }
    QJsonObject json{{u"enabled"_s, enabled},
                     {u"accountId"_s, accountId},
                     {u"folder"_s, folder},
                     {u"subfolders"_s, toString(subfolders)},
                     {u"naming"_s, naming.style == Naming::Style::Original ? u"original"_s : u"filesApp"_s},
                     {u"typePrefix"_s, naming.typePrefix},
                     {u"mask"_s, naming.mask},
                     {u"photos"_s, photos},
                     {u"videos"_s, videos},
                     {u"uploadSidecars"_s, uploadSidecars},
                     {u"showInLibrary"_s, showInLibrary}, // capture
                     {u"pauseOnMetered"_s, pauseOnMetered},
                     {u"pauseOnBattery"_s, pauseOnBattery},
                     {u"keepRunning"_s, keepRunning},
                     {u"startAtLogin"_s, startAtLogin},
                     {u"firstRunConfirmed"_s, firstRunConfirmed},
                     {u"sources"_s, sourceArray},
                     {u"devices"_s, deviceArray}};
    if (since)
        json.insert(u"since"_s, *since);
    return json;
}

BackupSettings BackupSettings::fromJson(const QJsonObject &json)
{
    const BackupSettings defaults;
    BackupSettings s;
    s.enabled = json.value(u"enabled"_s).toBool(defaults.enabled);
    s.accountId = json.value(u"accountId"_s).toString();
    s.folder = json.value(u"folder"_s).toString(defaults.folder);
    s.subfolders = subfoldersFromString(json.value(u"subfolders"_s).toString());
    s.naming.style = json.value(u"naming"_s).toString() == u"filesApp" ? Naming::Style::FilesApp : Naming::Style::Original;
    s.naming.typePrefix = json.value(u"typePrefix"_s).toBool(false);
    s.naming.mask = json.value(u"mask"_s).toString();
    s.photos = json.value(u"photos"_s).toBool(defaults.photos);
    s.videos = json.value(u"videos"_s).toBool(defaults.videos);
    if (json.contains(u"since"_s) && json.value(u"since"_s).isDouble())
        s.since = json.value(u"since"_s).toDouble();
    s.uploadSidecars = json.value(u"uploadSidecars"_s).toBool(defaults.uploadSidecars);
    s.showInLibrary = json.value(u"showInLibrary"_s).toBool(defaults.showInLibrary); // capture
    s.pauseOnMetered = json.value(u"pauseOnMetered"_s).toBool(defaults.pauseOnMetered);
    s.pauseOnBattery = json.value(u"pauseOnBattery"_s).toBool(defaults.pauseOnBattery);
    s.keepRunning = json.value(u"keepRunning"_s).toBool(defaults.keepRunning);
    s.startAtLogin = json.value(u"startAtLogin"_s).toBool(defaults.startAtLogin);
    s.firstRunConfirmed = json.value(u"firstRunConfirmed"_s).toBool(false);
    for (const auto &value : json.value(u"sources"_s).toArray()) {
        auto source = BackupSource::fromJson(value.toObject());
        if (!source.path.isEmpty())
            s.sources.append(source);
    }
    for (const auto &value : json.value(u"devices"_s).toArray()) {
        const auto o = value.toObject();
        KnownDevice d;
        d.id = o.value(u"id"_s).toString();
        d.label = o.value(u"label"_s).toString();
        d.choice = deviceChoiceFromString(o.value(u"choice"_s).toString());
        d.folder = o.value(u"folder"_s).toString();
        d.deleteAfterUpload = o.value(u"deleteAfterUpload"_s).toBool(false);
        if (!d.id.isEmpty())
            s.devices.append(d);
    }
    return s;
}

BackupSettings BackupSettings::load(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto document = QJsonDocument::fromJson(file.readAll());
    return document.isObject() ? fromJson(document.object()) : BackupSettings();
}

bool BackupSettings::save(const QString &path) const
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(toJson()).toJson(QJsonDocument::Indented));
    return file.commit();
}

const BackupSource *BackupSettings::source(const QString &id) const
{
    for (const auto &s : sources) {
        if (s.id == id)
            return &s;
    }
    return nullptr;
}

const KnownDevice *BackupSettings::device(const QString &id) const
{
    for (const auto &d : devices) {
        if (d.id == id)
            return &d;
    }
    return nullptr;
}

KnownDevice &BackupSettings::deviceEntry(const QString &id)
{
    for (auto &d : devices) {
        if (d.id == id)
            return d;
    }
    devices.append(KnownDevice{id, {}, DeviceChoice::Ask, {}, false});
    return devices.last();
}

QString folderSourceId(const QString &path)
{
    const QString canonical = QFileInfo(path).canonicalFilePath().isEmpty() ? QDir::cleanPath(path) : QFileInfo(path).canonicalFilePath();
    const QStorageInfo volume(canonical);
    const QByteArray key = canonical.toUtf8() + '\n' + volume.device();
    return u"folder:"_s + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(16));
}

} // namespace ncp::backup
