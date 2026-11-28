// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SmartRule.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>

using namespace Qt::StringLiterals;

namespace ncp::domain {

bool SmartCondition::operator==(const SmartCondition &) const = default;

namespace {

using Type = SmartCondition::Type;

const QList<std::pair<Type, QString>> &typeNames()
{
    static const QList<std::pair<Type, QString>> names{
        {Type::Person, u"person"_s},       {Type::Place, u"place"_s},
        {Type::Tag, u"tag"_s},             {Type::Album, u"album"_s},
        {Type::Favorite, u"favorite"_s},   {Type::MediaType, u"mediaType"_s},
        {Type::DateRange, u"dateRange"_s}, {Type::WithinLastDays, u"withinLastDays"_s},
        {Type::OlderThanDays, u"olderThanDays"_s}, {Type::Folder, u"folder"_s},
        {Type::Name, u"name"_s},           {Type::Text, u"text"_s},
        {Type::Camera, u"camera"_s},       {Type::Lens, u"lens"_s},
    };
    return names;
}

bool isTextType(Type type)
{
    switch (type) {
    case Type::Person:
    case Type::Place:
    case Type::Tag:
    case Type::Album:
    case Type::Folder:
    case Type::Name:
    case Type::Text:
    case Type::Camera:
    case Type::Lens:
    case Type::MediaType: return true;
    default: return false;
    }
}

QString mediaTypeLabel(const QString &value)
{
    if (value == u"photo")
        return QCoreApplication::translate("SmartRule", "a photo");
    if (value == u"video")
        return QCoreApplication::translate("SmartRule", "a video");
    if (value == u"livePhoto")
        return QCoreApplication::translate("SmartRule", "a Live Photo");
    if (value == u"screenshot")
        return QCoreApplication::translate("SmartRule", "a screenshot");
    if (value == u"raw")
        return QCoreApplication::translate("SmartRule", "a RAW photo");
    return value;
}

QString dateText(double seconds)
{
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(qint64(seconds)).date(), QLocale::ShortFormat);
}

QJsonObject group(SmartRule::Match match, const QList<SmartCondition> &conditions)
{
    QJsonArray array;
    for (const auto &condition : conditions)
        array.append(condition.toJson());
    switch (match) {
    case SmartRule::Match::All: return {{u"all"_s, array}};
    case SmartRule::Match::Any: return {{u"any"_s, array}};
    case SmartRule::Match::None: return {{u"not"_s, QJsonObject{{u"any"_s, array}}}};
    }
    return {{u"all"_s, array}};
}

QList<SmartCondition> conditionsOf(const QJsonArray &array)
{
    QList<SmartCondition> result;
    for (const auto &value : array)
        result.append(SmartCondition::fromJson(value.toObject()));
    return result;
}

} // namespace

QString SmartCondition::typeName() const
{
    if (type == Type::Group)
        return u"group"_s;
    if (type == Type::Unsupported)
        return u"unsupported"_s;
    for (const auto &[t, name] : typeNames()) {
        if (t == type)
            return name;
    }
    return {};
}

std::optional<SmartCondition::Type> SmartCondition::typeFromName(const QString &name)
{
    for (const auto &[t, n] : typeNames()) {
        if (n == name)
            return t;
    }
    if (name == u"group")
        return Type::Group;
    return std::nullopt;
}

bool SmartCondition::isIncomplete() const
{
    if (isTextType(type))
        return value.trimmed().isEmpty();
    switch (type) {
    case Type::DateRange: return end <= start;
    case Type::WithinLastDays:
    case Type::OlderThanDays: return days <= 0;
    case Type::Group: {
        for (const auto &child : children) {
            if (!child.isIncomplete())
                return false;
        }
        return true;
    }
    default: return false;
    }
}

bool SmartCondition::needsCamera() const
{
    if (type == Type::Camera || type == Type::Lens)
        return true;
    for (const auto &child : children) {
        if (child.needsCamera())
            return true;
    }
    return false;
}

QString SmartCondition::label() const
{
    const bool no = negated;
    switch (type) {
    case Type::Person: return (no ? QCoreApplication::translate("SmartRule", "Person is not %1") : QCoreApplication::translate("SmartRule", "Person is %1")).arg(value);
    case Type::Place: return (no ? QCoreApplication::translate("SmartRule", "Place is not %1") : QCoreApplication::translate("SmartRule", "Place is %1")).arg(value);
    case Type::Tag: return (no ? QCoreApplication::translate("SmartRule", "Tag is not %1") : QCoreApplication::translate("SmartRule", "Tag is %1")).arg(value);
    case Type::Album: return (no ? QCoreApplication::translate("SmartRule", "Not in album %1") : QCoreApplication::translate("SmartRule", "In album %1")).arg(value);
    case Type::Favorite: return no ? QCoreApplication::translate("SmartRule", "Not a favourite") : QCoreApplication::translate("SmartRule", "Favourite");
    case Type::MediaType: return (no ? QCoreApplication::translate("SmartRule", "Not %1", "Not a video") : QCoreApplication::translate("SmartRule", "Is %1", "Is a video")).arg(mediaTypeLabel(value));
    case Type::DateRange:
        return (no ? QCoreApplication::translate("SmartRule", "Not taken %1 – %2") : QCoreApplication::translate("SmartRule", "Taken %1 – %2")).arg(dateText(start), dateText(end - 1));
    case Type::WithinLastDays:
        return no ? QCoreApplication::translate("SmartRule", "Not taken in the last %n day(s)", nullptr, days)
                  : QCoreApplication::translate("SmartRule", "Taken in the last %n day(s)", nullptr, days);
    case Type::OlderThanDays:
        return no ? QCoreApplication::translate("SmartRule", "Not older than %n day(s)", nullptr, days)
                  : QCoreApplication::translate("SmartRule", "Older than %n day(s)", nullptr, days);
    case Type::Folder: return (no ? QCoreApplication::translate("SmartRule", "Not in folder %1") : QCoreApplication::translate("SmartRule", "In folder %1")).arg(value);
    case Type::Name: return (no ? QCoreApplication::translate("SmartRule", "Name does not contain “%1”") : QCoreApplication::translate("SmartRule", "Name contains “%1”")).arg(value);
    case Type::Text: return (no ? QCoreApplication::translate("SmartRule", "Does not mention “%1”") : QCoreApplication::translate("SmartRule", "Mentions “%1”")).arg(value);
    case Type::Camera: return (no ? QCoreApplication::translate("SmartRule", "Camera is not %1") : QCoreApplication::translate("SmartRule", "Camera is %1")).arg(value);
    case Type::Lens: return (no ? QCoreApplication::translate("SmartRule", "Lens is not %1") : QCoreApplication::translate("SmartRule", "Lens is %1")).arg(value);
    case Type::Group: {
        QStringList parts;
        for (const auto &child : children)
            parts.append(child.label());
        const QString joined = parts.join(groupAll ? QCoreApplication::translate("SmartRule", " and ") : QCoreApplication::translate("SmartRule", " or "));
        return no ? QCoreApplication::translate("SmartRule", "Not (%1)").arg(joined) : joined;
    }
    case Type::Unsupported: return QCoreApplication::translate("SmartRule", "A condition of a newer version");
    }
    return {};
}

QJsonObject SmartCondition::toJson() const
{
    QJsonObject json;
    if (type == Type::Unsupported) {
        json = raw;
    } else if (type == Type::Group) {
        json = group(groupAll ? SmartRule::Match::All : SmartRule::Match::Any, children);
    } else {
        json[u"type"_s] = typeName();
        if (isTextType(type))
            json[u"value"_s] = value;
        if (type == Type::DateRange) {
            json[u"start"_s] = start;
            json[u"end"_s] = end;
        }
        if (type == Type::WithinLastDays || type == Type::OlderThanDays)
            json[u"days"_s] = days;
    }
    // A negated unsupported condition came wrapped in "not" and is unwrapped again here.
    if (negated)
        return {{u"not"_s, json}};
    return json;
}

SmartCondition SmartCondition::fromJson(const QJsonObject &json)
{
    SmartCondition condition;
    if (json.contains(u"not")) {
        condition = fromJson(json.value(u"not").toObject());
        condition.negated = !condition.negated;
        return condition;
    }
    if (json.contains(u"all") || json.contains(u"any")) {
        condition.type = Type::Group;
        condition.groupAll = json.contains(u"all");
        condition.children = conditionsOf(json.value(condition.groupAll ? u"all" : u"any").toArray());
        return condition;
    }
    const auto type = typeFromName(json.value(u"type").toString());
    if (!type || *type == Type::Group) {
        condition.type = Type::Unsupported;
        condition.raw = json;
        return condition;
    }
    condition.type = *type;
    condition.value = json.value(u"value").toString();
    condition.start = json.value(u"start").toDouble();
    condition.end = json.value(u"end").toDouble();
    condition.days = json.value(u"days").toInt();
    return condition;
}

QList<SmartCondition> SmartRule::effectiveConditions() const
{
    QList<SmartCondition> result;
    for (const auto &condition : conditions) {
        if (!condition.isIncomplete())
            result.append(condition);
    }
    return result;
}

bool SmartRule::needsCamera() const
{
    for (const auto &condition : conditions) {
        if (condition.needsCamera())
            return true;
    }
    return false;
}

QString SmartRule::summary() const
{
    QStringList parts;
    for (const auto &condition : effectiveConditions())
        parts.append(condition.label());
    if (parts.isEmpty())
        return {};
    switch (match) {
    case Match::All: return parts.join(u" · "_s);
    case Match::Any: return QCoreApplication::translate("SmartRule", "Any of: %1").arg(parts.join(u", "_s));
    case Match::None: return QCoreApplication::translate("SmartRule", "None of: %1").arg(parts.join(u", "_s));
    }
    return {};
}

QJsonObject SmartRule::ruleJson() const
{
    return group(match, conditions);
}

QJsonObject SmartRule::toJson() const
{
    return {{u"version"_s, 1}, {u"rule"_s, ruleJson()}, {u"order"_s, newestFirst ? u"newest"_s : u"oldest"_s}, {u"limit"_s, limit}};
}

QString SmartRule::toJsonString() const
{
    return QString::fromUtf8(QJsonDocument(toJson()).toJson(QJsonDocument::Compact));
}

SmartRule SmartRule::fromJson(const QJsonObject &json)
{
    SmartRule rule;
    rule.newestFirst = json.value(u"order").toString(u"newest"_s) != u"oldest";
    rule.limit = std::max(0, json.value(u"limit").toInt());
    const QJsonObject top = json.contains(u"rule") ? json.value(u"rule").toObject() : json;
    if (top.contains(u"all")) {
        rule.match = Match::All;
        rule.conditions = conditionsOf(top.value(u"all").toArray());
    } else if (top.contains(u"any")) {
        rule.match = Match::Any;
        rule.conditions = conditionsOf(top.value(u"any").toArray());
    } else if (top.contains(u"not") && top.value(u"not").toObject().contains(u"any")) {
        rule.match = Match::None;
        rule.conditions = conditionsOf(top.value(u"not").toObject().value(u"any").toArray());
    } else if (!top.isEmpty()) {
        rule.conditions = {SmartCondition::fromJson(top)};
    }
    return rule;
}

SmartRule SmartRule::fromJsonString(const QString &json)
{
    return fromJson(QJsonDocument::fromJson(json.toUtf8()).object());
}

bool SmartRule::isRuleJson(const QString &json)
{
    const QString trimmed = json.trimmed();
    if (!trimmed.startsWith(u'{'))
        return false;
    return QJsonDocument::fromJson(trimmed.toUtf8()).object().contains(u"rule");
}

SmartRule SmartRule::fromSearchFilters(const QList<SearchFilter> &filters)
{
    using K = SearchFilter::Kind;
    // One list of conditions per chip kind, in the order the kinds first appear.
    QList<std::pair<K, QList<SmartCondition>>> byKind;
    auto add = [&](K kind, const SmartCondition &condition) {
        for (auto &[k, list] : byKind) {
            if (k == kind) {
                list.append(condition);
                return;
            }
        }
        byKind.append({kind, {condition}});
    };
    auto text = [](Type type, const QString &value) {
        SmartCondition c;
        c.type = type;
        c.value = value;
        return c;
    };
    for (const auto &filter : filters) {
        switch (filter.kind) {
        case K::Place: add(filter.kind, text(Type::Place, filter.name)); break;
        case K::Person: add(filter.kind, text(Type::Person, filter.name)); break;
        case K::Tag: add(filter.kind, text(Type::Tag, filter.name)); break;
        case K::Album: add(filter.kind, text(Type::Album, filter.name)); break;
        case K::DateRange: {
            SmartCondition c;
            c.type = Type::DateRange;
            c.start = filter.start;
            c.end = filter.end;
            add(filter.kind, c);
            break;
        }
        case K::Text:
        case K::Label: add(K::Text, text(Type::Text, filter.name)); break;
        case K::Favorites: add(filter.kind, SmartCondition{Type::Favorite}); break;
        // Photos and videos are one kind in the search (OR between them).
        case K::Videos: add(K::Photos, text(Type::MediaType, u"video"_s)); break;
        case K::Photos: add(K::Photos, text(Type::MediaType, u"photo"_s)); break;
        case K::FileType: {
            if (filter.name == u"raw") {
                add(filter.kind, text(Type::MediaType, u"raw"_s));
                break;
            }
            static const QHash<QString, QStringList> extensions{
                {u"jpeg"_s, {u".jpg"_s, u".jpeg"_s}}, {u"heic"_s, {u".heic"_s, u".heif"_s}}, {u"png"_s, {u".png"_s}},
                {u"gif"_s, {u".gif"_s}},              {u"webp"_s, {u".webp"_s}},             {u"tiff"_s, {u".tif"_s, u".tiff"_s}},
            };
            for (const auto &extension : extensions.value(filter.name))
                add(filter.kind, text(Type::Name, extension));
            break;
        }
        // Ratings need the culling tags the index does not hold yet (as in the search).
        case K::Rating: break;
        }
    }
    SmartRule rule;
    if (byKind.size() == 1 && byKind.first().second.size() > 1) {
        rule.match = Match::Any;
        rule.conditions = byKind.first().second;
        return rule;
    }
    for (const auto &[kind, list] : byKind) {
        if (list.size() == 1) {
            rule.conditions.append(list.first());
        } else {
            SmartCondition group;
            group.type = Type::Group;
            group.children = list;
            rule.conditions.append(group);
        }
    }
    return rule;
}

} // namespace ncp::domain
