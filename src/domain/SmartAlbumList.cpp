// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/Organize/SyncedList.swift, PhotosModel/Organize/SmartRules.swift.

#include "SmartAlbumList.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <cmath>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace {
QString sortedJson(const QJsonObject &object)
{
    // QJsonObject keeps its keys sorted, so its compact form is the sorted-keys encoding.
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}
} // namespace

// MARK: - SmartAlbumRecord

QJsonObject SmartAlbumRecord::toJson() const
{
    QJsonObject json = extra;
    json[u"id"_s] = id;
    json[u"name"_s] = name;
    json[u"rule"_s] = rule;
    json[u"sort"_s] = newestFirst ? u"newestFirst"_s : u"oldestFirst"_s;
    if (limit > 0)
        json[u"limit"_s] = limit;
    else
        json.remove(u"limit"_s);
    json[u"modifiedAt"_s] = modifiedAt;
    if (deleted)
        json[u"deleted"_s] = true;
    else
        json.remove(u"deleted"_s);
    return json;
}

std::optional<SmartAlbumRecord> SmartAlbumRecord::fromJson(const QJsonObject &json)
{
    if (!json.value(u"id").isString() || json.value(u"id").toString().isEmpty())
        return std::nullopt;
    SmartAlbumRecord record;
    record.extra = json;
    record.id = json.value(u"id").toString();
    record.name = json.value(u"name").toString();
    record.rule = json.value(u"rule").isObject() ? json.value(u"rule").toObject() : QJsonObject{{u"all"_s, QJsonArray()}};
    record.newestFirst = json.value(u"sort").toString() != u"oldestFirst";
    record.limit = std::max(0, json.value(u"limit").toInt());
    record.modifiedAt = json.value(u"modifiedAt").toDouble();
    record.deleted = json.value(u"deleted").toBool();
    return record;
}

SmartRule SmartAlbumRecord::smartRule() const
{
    return SmartRule::fromJson(QJsonObject{{u"rule"_s, rule}, {u"order"_s, newestFirst ? u"newest"_s : u"oldest"_s}, {u"limit"_s, limit}});
}

void SmartAlbumRecord::setSmartRule(const SmartRule &value)
{
    rule = value.ruleJson();
    newestFirst = value.newestFirst;
    limit = std::max(0, value.limit);
}

// MARK: - SmartAlbumList

std::optional<SmartAlbumList> SmartAlbumList::decode(const QByteArray &data)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;
    const QJsonObject object = document.object();
    SmartAlbumList list;
    list.version = object.contains(u"version") ? object.value(u"version").toInt(currentVersion) : currentVersion;
    for (const auto &value : object.value(u"items").toArray()) {
        if (const auto record = SmartAlbumRecord::fromJson(value.toObject()))
            list.records.push_back(*record);
    }
    return list;
}

QJsonObject SmartAlbumList::toJson() const
{
    QJsonArray items;
    for (const auto &record : records)
        items.append(record.toJson());
    return {{u"version"_s, version}, {u"items"_s, items}};
}

QByteArray SmartAlbumList::encode() const
{
    return QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
}

std::vector<SmartAlbumRecord> SmartAlbumList::live() const
{
    std::vector<SmartAlbumRecord> result;
    for (const auto &record : records) {
        if (!record.deleted)
            result.push_back(record);
    }
    return result;
}

const SmartAlbumRecord *SmartAlbumList::find(const QString &id) const
{
    for (const auto &record : records) {
        if (record.id == id)
            return &record;
    }
    return nullptr;
}

const SmartAlbumRecord &SmartAlbumList::winner(const SmartAlbumRecord &a, const SmartAlbumRecord &b)
{
    if (a.modifiedAt != b.modifiedAt)
        return a.modifiedAt > b.modifiedAt ? a : b;
    if (a.deleted != b.deleted)
        return a.deleted ? a : b;
    return sortedJson(a.toJson()) <= sortedJson(b.toJson()) ? a : b;
}

SmartAlbumList SmartAlbumList::merged(const SmartAlbumList &other, double now) const
{
    QHash<QString, SmartAlbumRecord> byId;
    QStringList order;
    for (const auto *list : {&records, &other.records}) {
        for (const auto &record : *list) {
            const auto existing = byId.constFind(record.id);
            if (existing != byId.cend()) {
                const SmartAlbumRecord kept = winner(*existing, record);
                byId.insert(record.id, kept);
            } else {
                byId.insert(record.id, record);
                order.append(record.id);
            }
        }
    }
    const double cutoff = now - tombstoneLifetime;
    SmartAlbumList result;
    result.version = std::max(version, other.version);
    for (const auto &id : std::as_const(order)) {
        const auto &record = byId[id];
        if (record.deleted && record.modifiedAt < cutoff)
            continue;
        result.records.push_back(record);
    }
    return result;
}

double SmartAlbumList::stamp(std::optional<double> previous, double now)
{
    if (!previous || *previous < now)
        return now;
    return *previous + 0.001;
}

void SmartAlbumList::upsert(SmartAlbumRecord record, double now)
{
    for (auto &existing : records) {
        if (existing.id == record.id) {
            record.modifiedAt = stamp(existing.modifiedAt, now);
            existing = record;
            return;
        }
    }
    record.modifiedAt = stamp(std::nullopt, now);
    records.push_back(record);
}

void SmartAlbumList::remove(const QString &id, double now)
{
    for (auto &existing : records) {
        if (existing.id == id) {
            existing.deleted = true;
            existing.modifiedAt = stamp(existing.modifiedAt, now);
            return;
        }
    }
}

// MARK: - Syncing with the device's rows

namespace SmartAlbumSyncing {

bool matches(const SmartAlbumRow &row, const SmartAlbumRecord &record)
{
    return !record.deleted && row.name == record.name && SmartRule::fromJsonString(row.rule) == record.smartRule();
}

SmartAlbumList reconcile(const SmartAlbumList &known, const std::vector<SmartAlbumRow> &rows, double now)
{
    SmartAlbumList result = known;
    QSet<QString> present;
    for (const auto &row : rows) {
        present.insert(row.id);
        const SmartAlbumRecord *record = result.find(row.id);
        if (record && matches(row, *record))
            continue;
        SmartAlbumRecord changed = record ? *record : SmartAlbumRecord();
        changed.id = row.id;
        changed.name = row.name;
        changed.deleted = false;
        changed.setSmartRule(SmartRule::fromJsonString(row.rule));
        result.upsert(changed, now);
    }
    for (const auto &record : known.records) {
        if (!record.deleted && !present.contains(record.id))
            result.remove(record.id, now);
    }
    return result;
}

Changes changes(const SmartAlbumList &merged, const std::vector<SmartAlbumRow> &rows)
{
    Changes result;
    QHash<QString, const SmartAlbumRow *> byId;
    for (const auto &row : rows)
        byId.insert(row.id, &row);
    for (const auto &record : merged.records) {
        const SmartAlbumRow *row = byId.value(record.id);
        if (record.deleted) {
            if (row)
                result.removals.append(record.id);
        } else if (!row || !matches(*row, record)) {
            result.upserts.push_back(record);
        }
    }
    return result;
}

} // namespace SmartAlbumSyncing

} // namespace ncp::domain
