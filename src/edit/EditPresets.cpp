// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditPresets.h"

#include "EditLibrary.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QTimeZone>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <map>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcEditPresets, "ncp.edit.presets")

namespace ncp::edit {

// MARK: - The file

QString EditPresetFile::formatDate(const QDateTime &date)
{
    return date.toUTC().toString(u"yyyy-MM-dd'T'HH:mm:ss.zzz'Z'"_s);
}

QDateTime EditPresetFile::now()
{
    return QDateTime::fromMSecsSinceEpoch(QDateTime::currentMSecsSinceEpoch(), QTimeZone::UTC);
}

std::optional<EditPresetFile::Contents> EditPresetFile::read(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root.value(u"format").toString() != format)
        return std::nullopt;
    Contents contents;
    contents.root = root;
    if (root.value(u"version").toInt(0) > version) {
        contents.newerVersion = true;
        return contents;
    }
    if (!root.value(u"presets").isArray())
        return std::nullopt;
    for (const auto &value : root.value(u"presets").toArray()) {
        const QJsonObject object = value.toObject();
        EditPreset preset;
        preset.source = object;
        preset.id = object.value(u"id").toString();
        preset.updatedAt = EditRecipe::parseDate(object.value(u"updatedAt").toString());
        if (preset.id.isEmpty() || !preset.updatedAt.isValid())
            continue;
        if (object.value(u"deleted").toBool(false)) {
            preset.deleted = true;
            contents.presets.push_back(std::move(preset));
            continue;
        }
        preset.name = object.value(u"name").toString();
        const auto parsed = EditRecipe::parse(object.value(u"recipe").toObject());
        // A preset made by a newer version (or one this version cannot read) is not shown, but kept as it is: it
        // is merged and written back unchanged, never dropped from the file.
        if (preset.name.isEmpty() || !parsed.recipe)
            preset.readable = false;
        else
            preset.recipe = parsed.recipe->look();
        contents.presets.push_back(std::move(preset));
    }
    return contents;
}

std::optional<std::vector<EditPreset>> EditPresetFile::decode(const QByteArray &json)
{
    auto contents = read(json);
    if (!contents || contents->newerVersion)
        return std::nullopt;
    return std::move(contents->presets);
}

QByteArray EditPresetFile::encode(const std::vector<EditPreset> &presets, const QJsonObject &base)
{
    QJsonArray list;
    for (const auto &preset : presets) {
        if (!preset.readable) {
            list.append(preset.source);
            continue;
        }
        // The preset as it was read, the known keys rewritten.
        QJsonObject object = preset.source;
        object.insert(u"id"_s, preset.id);
        object.insert(u"updatedAt"_s, formatDate(preset.updatedAt));
        if (preset.deleted) {
            object.remove(u"name"_s);
            object.remove(u"recipe"_s);
            object.insert(u"deleted"_s, true);
        } else {
            object.remove(u"deleted"_s);
            object.insert(u"name"_s, preset.name);
            // An unchanged look is written as it was read (keys of other apps in the recipe stay).
            const QJsonObject read = preset.source.value(u"recipe"_s).toObject();
            const auto parsed = read.isEmpty() ? EditRecipe::ParseResult() : EditRecipe::parse(read);
            QJsonObject recipe;
            if (parsed.recipe && parsed.recipe->look() == preset.recipe.look()) {
                recipe = read;
            } else {
                recipe = preset.recipe.look().toJsonObject();
            }
            recipe.remove(u"geometry"_s);
            recipe.remove(u"original"_s);
            recipe.remove(u"live"_s);
            recipe.remove(u"retouch"_s);
            object.insert(u"recipe"_s, recipe);
        }
        list.append(object);
    }
    QJsonObject root = base;
    root.insert(u"format"_s, format);
    root.insert(u"version"_s, version);
    root.insert(u"presets"_s, list);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

std::vector<EditPreset> EditPresetFile::merge(const std::vector<EditPreset> &local, const std::vector<EditPreset> &remote)
{
    std::map<QString, EditPreset> byId;
    for (const auto *list : {&local, &remote}) {
        for (const auto &preset : *list) {
            const auto it = byId.find(preset.id);
            if (it != byId.end() && it->second.updatedAt >= preset.updatedAt)
                continue;
            byId[preset.id] = preset;
        }
    }
    std::vector<EditPreset> result;
    for (auto &[id, preset] : byId)
        result.push_back(std::move(preset));
    std::stable_sort(result.begin(), result.end(), [](const EditPreset &a, const EditPreset &b) { return a.updatedAt < b.updatedAt; });
    return result;
}

std::vector<EditPreset> EditPresetFile::builtIn()
{
    // Ported from photos-apple: PhotosMedia/Editing/EditPresets.swift (EditPreset.BuiltIn).
    const auto make = [](const char *name, auto configure) {
        EditPreset preset;
        preset.id = u"builtin."_s + QString::fromLatin1(name);
        preset.name = QString::fromLatin1(name);
        preset.updatedAt = QDateTime::fromMSecsSinceEpoch(0, QTimeZone::UTC);
        configure(preset.recipe.edits);
        return preset;
    };
    const auto curve = [](std::vector<CurvePoint> points) { return ToneCurve(std::move(points)); };
    std::vector<EditPreset> list;
    list.push_back(make("vivid", [&](PhotoEdits &e) {
        e.adjustments.vibrance = 0.35;
        e.adjustments.contrast = 1.06;
        e.curves[ToneCurves::Rgb] = curve({{0, 0}, {0.25, 0.22}, {0.75, 0.79}, {1, 1}});
    }));
    list.push_back(make("warm", [](PhotoEdits &e) {
        e.adjustments.warmth = 0.3;
        e.colorMixer[ColorMixer::Orange] = {0, 0.12, 0.08};
        e.colorMixer[ColorMixer::Yellow] = {0, 0.1, 0};
    }));
    list.push_back(make("cool", [](PhotoEdits &e) {
        e.adjustments.warmth = -0.25;
        e.colorMixer[ColorMixer::Blue] = {0, 0.15, -0.05};
        e.colorMixer[ColorMixer::Aqua] = {0, 0.1, 0};
    }));
    list.push_back(make("matte", [&](PhotoEdits &e) {
        e.adjustments.saturation = 0.9;
        e.curves[ToneCurves::Rgb] = curve({{0, 0.08}, {0.5, 0.5}, {1, 0.94}});
    }));
    list.push_back(make("blackAndWhite", [&](PhotoEdits &e) {
        e.adjustments.saturation = 0;
        e.adjustments.contrast = 1.12;
        e.curves[ToneCurves::Rgb] = curve({{0, 0.02}, {0.3, 0.25}, {0.7, 0.76}, {1, 1}});
    }));
    list.push_back(make("dramaticSky", [](PhotoEdits &e) {
        MaskAdjustment sky;
        sky.target = MaskTarget::Sky;
        sky.adjustments.exposure = -0.45;
        sky.adjustments.contrast = 1.15;
        sky.adjustments.saturation = 1.2;
        e.masks = {sky};
    }));
    list.push_back(make("portrait", [](PhotoEdits &e) {
        MaskAdjustment subject;
        subject.target = MaskTarget::Subject;
        subject.adjustments.exposure = 0.25;
        subject.adjustments.vibrance = 0.15;
        MaskAdjustment background;
        background.target = MaskTarget::Background;
        background.adjustments.exposure = -0.2;
        background.adjustments.saturation = 0.85;
        e.masks = {subject, background};
    }));
    list.push_back(make("night", [](PhotoEdits &e) {
        e.adjustments.noiseReduction = 0.45;
        e.adjustments.colorNoiseReduction = 0.7;
        e.adjustments.shadows = 0.25;
        e.adjustments.highlights = 0.85;
    }));
    return list;
}

// MARK: - Sync (worker thread)

namespace {
struct SyncState
{
    std::vector<EditPreset> presets;
    QString etag;
    bool pending = false;
    bool ok = true;
    /// The server's file as read (written back with its unknown keys).
    QJsonObject root;
    /// The server's file is of a newer version: never written over (EDIT-FORMAT §3.1).
    bool serverNewer = false;
};

QString etagOf(const net::Response &response)
{
    QString etag = QString::fromUtf8(response.header("oc-etag"));
    if (etag.isEmpty())
        etag = QString::fromUtf8(response.header("etag"));
    etag.remove(u'"');
    return etag;
}

/// EDIT-FORMAT §5: PUT with If-Match / If-None-Match; on 412 merge with the server's file preset by preset.
SyncState syncPresets(const net::ServerConnection &connection, SyncState state)
{
    net::DavClient dav(connection);
    const QUrl url = connection.filesUrl(EditPresets::serverPath());
    const auto pull = [&]() {
        const auto response = dav.get(url);
        if (response.status == 404) {
            state.etag.clear();
            return false;
        }
        net::HttpClient::throwIfError(response);
        const auto contents = EditPresetFile::read(response.data);
        state.etag = etagOf(response);
        if (contents && contents->newerVersion) {
            // Written by a newer app: its presets are not ours to rewrite. Ours stay on this device, unsent.
            if (!state.serverNewer)
                qCWarning(lcEditPresets) << "the server's presets file is of a newer version; presets are not uploaded";
            state.serverNewer = true;
            return true;
        }
        state.serverNewer = false;
        state.root = contents ? contents->root : QJsonObject();
        const auto remote = contents ? contents->presets : std::vector<EditPreset>();
        const auto merged = EditPresetFile::merge(state.presets, remote);
        QSet<QString> mergedKeys, remoteKeys;
        for (const auto &p : merged)
            mergedKeys.insert(p.id + u'|' + QString::number(p.updatedAt.toMSecsSinceEpoch()));
        for (const auto &p : remote)
            remoteKeys.insert(p.id + u'|' + QString::number(p.updatedAt.toMSecsSinceEpoch()));
        state.pending = state.pending || mergedKeys != remoteKeys;
        state.presets = merged;
        return true;
    };
    const auto put = [&](int attempt, auto &self) -> int {
        if (state.serverNewer)
            return 412;
        net::Request request;
        request.method = "PUT";
        request.url = url;
        request.headers = connection.standardHeaders();
        request.header("Content-Type", "application/json; charset=utf-8");
        if (state.etag.isEmpty())
            request.header("If-None-Match", "*");
        else
            request.header("If-Match", '"' + state.etag.toUtf8() + '"');
        request.body = EditPresetFile::encode(state.presets, state.root);
        const auto response = dav.send(request);
        if ((response.status == 404 || response.status == 409) && attempt == 0) {
            dav.mkcolRecursive(QFileInfo(EditPresets::serverPath()).path());
            return self(1, self);
        }
        if (response.isSuccess()) {
            state.etag = etagOf(response);
            state.pending = false;
        } else if (response.status != 412) {
            net::HttpClient::throwIfError(response);
        }
        return response.status;
    };
    try {
        for (int round = 0; round < 3; ++round) {
            if (state.pending && !state.serverNewer) {
                if (put(0, put) != 412)
                    return state;
                if (!pull())
                    continue;
                continue;
            }
            const auto listing = dav.propfind(url, 0, {dav::prop::etag});
            const QString etag = listing.empty() ? QString() : listing.front().string(dav::prop::etag).value_or(QString()).remove(u'"');
            if (!etag.isEmpty() && etag == state.etag)
                return state;
            pull();
            if (!state.pending || state.serverNewer)
                return state;
        }
    } catch (const net::NetworkError &error) {
        if (error.status() == 404) {
            // No file yet: the first preset creates it.
            state.etag.clear();
            state.serverNewer = false;
            if (state.pending) {
                try {
                    put(0, put);
                } catch (const net::NetworkError &) {
                    state.ok = false;
                }
            }
            return state;
        }
        qCWarning(lcEditPresets) << "presets not synced:" << error.what();
        state.ok = false;
    }
    return state;
}
} // namespace

// MARK: - EditPresets

EditPresets::EditPresets(net::ServerConnection connection, QString stateFile, EditLibrary *library, QObject *parent)
    : QObject(parent)
    , m_connection(std::move(connection))
    , m_stateFile(std::move(stateFile))
    , m_library(library)
{
    load();
    m_batchTimer.setInterval(0);
    connect(&m_batchTimer, &QTimer::timeout, this, &EditPresets::batchStep);
}

EditPresets::~EditPresets() = default;

void EditPresets::load()
{
    QFile file(m_stateFile);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject state = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonObject saved = state.value(u"file").toObject();
    m_presets = EditPresetFile::decode(QJsonDocument(saved).toJson()).value_or(std::vector<EditPreset>());
    m_serverRoot = saved;
    m_serverRoot.remove(u"presets"_s);
    m_serverEtag = state.value(u"serverEtag").toString();
    m_serverNewer = state.value(u"serverNewer").toBool();
    m_pending = state.value(u"pending").toBool();
}

void EditPresets::persist() const
{
    if (m_stateFile.isEmpty())
        return;
    QDir().mkpath(QFileInfo(m_stateFile).path());
    const QJsonObject state{{u"file"_s, QJsonDocument::fromJson(EditPresetFile::encode(m_presets, m_serverRoot)).object()},
                            {u"serverEtag"_s, m_serverEtag},
                            {u"serverNewer"_s, m_serverNewer},
                            {u"pending"_s, m_pending}};
    QSaveFile file(m_stateFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(state).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

std::vector<EditPreset> EditPresets::userPresets() const
{
    std::vector<EditPreset> list;
    for (const auto &p : m_presets)
        if (!p.deleted && p.readable)
            list.push_back(p);
    std::stable_sort(list.begin(), list.end(), [](const EditPreset &a, const EditPreset &b) { return a.updatedAt > b.updatedAt; });
    return list;
}

std::optional<EditPreset> EditPresets::preset(const QString &id) const
{
    for (const auto &p : EditPresetFile::builtIn())
        if (p.id == id)
            return p;
    for (const auto &p : m_presets)
        if (p.id == id && !p.deleted && p.readable)
            return p;
    return std::nullopt;
}

QString EditPresets::displayName(const QString &id) const
{
    static const QHash<QString, const char *> names{
        {u"builtin.vivid"_s, QT_TR_NOOP("Vivid")},           {u"builtin.warm"_s, QT_TR_NOOP("Warm")},
        {u"builtin.cool"_s, QT_TR_NOOP("Cool")},             {u"builtin.matte"_s, QT_TR_NOOP("Matte")},
        {u"builtin.blackAndWhite"_s, QT_TR_NOOP("Black & White")}, {u"builtin.dramaticSky"_s, QT_TR_NOOP("Dramatic Sky")},
        {u"builtin.portrait"_s, QT_TR_NOOP("Portrait Pop")}, {u"builtin.night"_s, QT_TR_NOOP("Clean Night")}};
    if (const auto it = names.find(id); it != names.end())
        return tr(it.value());
    const auto found = preset(id);
    return found ? found->name : QString();
}

QVariantList EditPresets::presetList() const
{
    QVariantList list;
    for (const auto &p : EditPresetFile::builtIn())
        list.append(QVariantMap{{u"id"_s, p.id}, {u"name"_s, displayName(p.id)}, {u"builtIn"_s, true}});
    for (const auto &p : userPresets())
        list.append(QVariantMap{{u"id"_s, p.id}, {u"name"_s, p.name}, {u"builtIn"_s, false}});
    return list;
}

void EditPresets::changed()
{
    m_pending = true;
    persist();
    Q_EMIT presetsChanged();
    sync();
}

QString EditPresets::save(const QString &name, const EditRecipe &look)
{
    EditPreset preset;
    preset.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    preset.name = name.trimmed().isEmpty() ? tr("My Preset") : name.trimmed();
    preset.recipe = look.look();
    preset.updatedAt = EditPresetFile::now();
    m_presets.push_back(preset);
    changed();
    return preset.id;
}

void EditPresets::rename(const QString &id, const QString &name)
{
    for (auto &p : m_presets) {
        if (p.id == id && !p.deleted && p.readable && !name.trimmed().isEmpty()) {
            p.name = name.trimmed();
            p.updatedAt = EditPresetFile::now();
            changed();
            return;
        }
    }
}

void EditPresets::remove(const QString &id)
{
    if (id.startsWith(u"builtin."))
        return;
    std::erase_if(m_presets, [&](const EditPreset &p) { return p.id == id; });
    EditPreset marker;
    marker.id = id;
    marker.updatedAt = EditPresetFile::now();
    marker.deleted = true;
    m_presets.push_back(marker);
    changed();
}

void EditPresets::sync()
{
    if (m_syncing) {
        m_syncAgain = true;
        return;
    }
    if (!m_connection.serverUrl.isValid())
        return;
    m_syncing = true;
    SyncState state{m_presets, m_serverEtag, m_pending, true, m_serverRoot, m_serverNewer};
    const auto connection = m_connection;
    QtConcurrent::run([connection, state]() { return syncPresets(connection, state); }).then(this, [this, state](const SyncState &result) {
        m_syncing = false;
        if (result.ok) {
            // Changes made while the sync ran stay: merged again, and sent next time.
            const bool localChanged = !(m_presets == state.presets);
            m_presets = EditPresetFile::merge(m_presets, result.presets);
            m_serverEtag = result.etag;
            m_serverRoot = result.root;
            m_serverRoot.remove(u"presets"_s);
            m_serverNewer = result.serverNewer;
            m_pending = result.pending || localChanged;
            persist();
            Q_EMIT presetsChanged();
            if (localChanged)
                m_syncAgain = true;
        }
        if (m_syncAgain) {
            m_syncAgain = false;
            sync();
        }
    });
}

// MARK: - Batch

void EditPresets::applyToPhotos(const QString &presetId, const QVariantList &fileIds)
{
    const auto found = preset(presetId);
    if (!found || !m_library || fileIds.isEmpty())
        return;
    m_batch.clear();
    for (const auto &v : fileIds)
        m_batch.push_back(FileId(v.toLongLong()));
    std::reverse(m_batch.begin(), m_batch.end());
    m_batchLook = found->recipe;
    m_batchDone = 0;
    m_batchChanged = 0;
    m_batchTotal = int(m_batch.size());
    Q_EMIT batchChanged();
    m_batchTimer.start();
}

void EditPresets::cancelBatch()
{
    if (m_batch.empty())
        return;
    m_batch.clear();
    m_batchTimer.stop();
    Q_EMIT batchChanged();
    Q_EMIT batchFinished(m_batchChanged);
}

void EditPresets::batchStep()
{
    // A few photos per turn of the event loop: the window stays responsive and the progress moves.
    for (int i = 0; i < 8 && !m_batch.empty(); ++i) {
        const FileId fileId = m_batch.back();
        m_batch.pop_back();
        ++m_batchDone;
        if (!m_library || !m_library->isEditable(fileId) || m_library->isNewerFormat(fileId))
            continue;
        const auto found = m_library->item(fileId);
        EditRecipe target = m_library->recipe(fileId).value_or(EditRecipe());
        target.applyLook(m_batchLook, found && MimeTypes::isRaw(found->mimeType, found->name));
        m_library->save(fileId, target);
        ++m_batchChanged;
    }
    Q_EMIT batchChanged();
    if (m_batch.empty()) {
        m_batchTimer.stop();
        Q_EMIT batchFinished(m_batchChanged);
    }
}

} // namespace ncp::edit
