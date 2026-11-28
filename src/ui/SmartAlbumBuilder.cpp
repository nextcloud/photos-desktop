// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SmartAlbumBuilder.h"

#include "core/InsightsService.h"
#include "store/OrganizeStore.h"
#include "store/SearchStore.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QThreadStorage>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcSmartBuilder, "ncp.ui.smartbuilder")

using namespace Qt::StringLiterals;
using ncp::domain::SmartCondition;
using ncp::domain::SmartRule;

namespace ncp::ui {

namespace {

store::AccountStore &reader(const QString &path)
{
    static QThreadStorage<QHash<QString, store::AccountStore *>> storage;
    auto &map = storage.localData();
    auto *found = map.value(path);
    if (!found) {
        found = new store::AccountStore(path, store::Database::Mode::ReadOnly);
        map.insert(path, found);
    }
    return *found;
}

QString isoDate(double seconds)
{
    return seconds > 0 ? QDateTime::fromSecsSinceEpoch(qint64(seconds)).date().toString(Qt::ISODate) : QString();
}

double fromIsoDate(const QString &text, bool endOfDay)
{
    const QDate date = QDate::fromString(text.trimmed(), Qt::ISODate);
    if (!date.isValid())
        return 0;
    return double(QDateTime(endOfDay ? date.addDays(1) : date, QTime(0, 0)).toSecsSinceEpoch());
}

} // namespace

SmartAlbumBuilder::SmartAlbumBuilder(QObject *parent)
    : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(250);
    connect(&m_debounce, &QTimer::timeout, this, &SmartAlbumBuilder::recount);
}

void SmartAlbumBuilder::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    loadVocabulary();
    changed();
}

void SmartAlbumBuilder::loadVocabulary()
{
    if (!m_session)
        return;
    const QString path = m_session->databasePath();
    struct Loaded
    {
        domain::SearchVocabulary vocabulary;
        bool camera = false;
        QStringList cameras, lenses;
    };
    QtConcurrent::run([path] {
        Loaded loaded;
        try {
            auto &db = reader(path).db();
            loaded.vocabulary = store::Discover::vocabulary(db);
            loaded.camera = store::Organize::hasCameraDetails(db);
            loaded.cameras = store::Organize::cameraNames(db, false);
            loaded.lenses = store::Organize::cameraNames(db, true);
        } catch (const store::SqlError &error) {
            qCWarning(lcSmartBuilder) << error.message();
        }
        return loaded;
    }).then(this, [this](const Loaded &loaded) {
        m_places = loaded.vocabulary.places.mid(0, 500);
        m_people = loaded.vocabulary.people;
        m_tags.clear();
        for (const auto &tag : loaded.vocabulary.tags)
            m_tags.append(tag.name);
        m_albums.clear();
        for (const auto &album : loaded.vocabulary.albums)
            m_albums.append(album.title);
        m_hasCamera = loaded.camera;
        m_cameras = loaded.cameras;
        m_lenses = loaded.lenses;
        Q_EMIT vocabularyChanged();
    });
}

void SmartAlbumBuilder::setName(const QString &name)
{
    if (m_name == name)
        return;
    m_name = name;
    Q_EMIT nameChanged();
    Q_EMIT ruleChanged(); // canSave
}

QString SmartAlbumBuilder::match() const
{
    switch (m_rule.match) {
    case SmartRule::Match::All: return u"all"_s;
    case SmartRule::Match::Any: return u"any"_s;
    case SmartRule::Match::None: return u"none"_s;
    }
    return u"all"_s;
}

void SmartAlbumBuilder::setMatch(const QString &match)
{
    const auto value = match == u"any" ? SmartRule::Match::Any : match == u"none" ? SmartRule::Match::None : SmartRule::Match::All;
    if (value == m_rule.match)
        return;
    m_rule.match = value;
    changed();
}

void SmartAlbumBuilder::setNewestFirst(bool value)
{
    if (value == m_rule.newestFirst)
        return;
    m_rule.newestFirst = value;
    changed();
}

void SmartAlbumBuilder::setLimit(int value)
{
    value = std::max(0, value);
    if (value == m_rule.limit)
        return;
    m_rule.limit = value;
    changed();
}

QVariantList SmartAlbumBuilder::conditions() const
{
    QVariantList list;
    for (const auto &c : m_rule.conditions) {
        list.append(QVariantMap{{u"type"_s, c.typeName()},
                                {u"value"_s, c.value},
                                {u"date"_s, isoDate(c.start)},
                                {u"dateTo"_s, c.end > 0 ? isoDate(c.end - 1) : QString()},
                                {u"days"_s, c.days},
                                {u"negated"_s, c.negated},
                                {u"label"_s, c.label()},
                                {u"incomplete"_s, c.isIncomplete()},
                                // Groups (from saved searches) and unknown conditions are shown, not edited.
                                {u"editable"_s, c.type != SmartCondition::Type::Group && c.type != SmartCondition::Type::Unsupported}});
    }
    return list;
}

bool SmartAlbumBuilder::canSave() const
{
    return m_session && !m_name.trimmed().isEmpty() && !m_rule.isEmpty();
}

QVariantList SmartAlbumBuilder::conditionTypes() const
{
    QVariantList types{
        QVariantMap{{u"type"_s, u"place"_s}, {u"label"_s, tr("Place")}},
        QVariantMap{{u"type"_s, u"person"_s}, {u"label"_s, tr("Person")}},
        QVariantMap{{u"type"_s, u"tag"_s}, {u"label"_s, tr("Tag")}},
        QVariantMap{{u"type"_s, u"album"_s}, {u"label"_s, tr("Album")}},
        QVariantMap{{u"type"_s, u"favorite"_s}, {u"label"_s, tr("Favourite")}},
        QVariantMap{{u"type"_s, u"mediaType"_s}, {u"label"_s, tr("Kind")}},
        QVariantMap{{u"type"_s, u"dateRange"_s}, {u"label"_s, tr("Date Range")}},
        QVariantMap{{u"type"_s, u"withinLastDays"_s}, {u"label"_s, tr("Taken in the Last Days")}},
        QVariantMap{{u"type"_s, u"olderThanDays"_s}, {u"label"_s, tr("Older Than")}},
        QVariantMap{{u"type"_s, u"folder"_s}, {u"label"_s, tr("Folder")}},
        QVariantMap{{u"type"_s, u"name"_s}, {u"label"_s, tr("File Name")}},
        QVariantMap{{u"type"_s, u"text"_s}, {u"label"_s, tr("Any Text")}},
    };
    // create-finish: always offered; choosing one starts reading the camera details (Apple §16.4.1).
    types.append(QVariantMap{{u"type"_s, u"camera"_s}, {u"label"_s, tr("Camera")}});
    types.append(QVariantMap{{u"type"_s, u"lens"_s}, {u"label"_s, tr("Lens")}});
    return types;
}

void SmartAlbumBuilder::startNew()
{
    m_albumId.clear();
    m_name.clear();
    m_rule = SmartRule{};
    m_rule.conditions = {SmartCondition{SmartCondition::Type::Place}};
    Q_EMIT loaded();
    Q_EMIT nameChanged();
    changed();
}

bool SmartAlbumBuilder::load(const QString &id)
{
    if (!m_session)
        return false;
    try {
        const auto found = store::Organize::smartAlbumRule(m_session->store().db(), id);
        if (!found)
            return false;
        m_albumId = id;
        m_name = found->first;
        m_rule = found->second;
    } catch (const store::SqlError &error) {
        qCWarning(lcSmartBuilder) << error.message();
        return false;
    }
    Q_EMIT loaded();
    Q_EMIT nameChanged();
    changed();
    return true;
}

void SmartAlbumBuilder::addCondition(const QString &type)
{
    const auto parsed = SmartCondition::typeFromName(type);
    if (!parsed || *parsed == SmartCondition::Type::Group)
        return;
    SmartCondition c{*parsed};
    if (c.type == SmartCondition::Type::MediaType)
        c.value = u"video"_s;
    if (c.type == SmartCondition::Type::WithinLastDays || c.type == SmartCondition::Type::OlderThanDays)
        c.days = 30;
    if (c.type == SmartCondition::Type::DateRange) {
        const QDate today = QDate::currentDate();
        c.start = double(QDateTime(QDate(today.year(), 1, 1), QTime(0, 0)).toSecsSinceEpoch());
        c.end = double(QDateTime(today.addDays(1), QTime(0, 0)).toSecsSinceEpoch());
    }
    m_rule.conditions.append(c);
    changed();
}

void SmartAlbumBuilder::removeCondition(int index)
{
    if (index < 0 || index >= m_rule.conditions.size())
        return;
    m_rule.conditions.removeAt(index);
    changed();
}

void SmartAlbumBuilder::setConditionField(int index, const QString &field, const QVariant &value)
{
    if (index < 0 || index >= m_rule.conditions.size())
        return;
    auto &c = m_rule.conditions[index];
    if (field == u"value")
        c.value = value.toString();
    else if (field == u"negated")
        c.negated = value.toBool();
    else if (field == u"days")
        c.days = std::max(0, value.toInt());
    else if (field == u"date")
        c.start = fromIsoDate(value.toString(), false);
    else if (field == u"dateTo")
        c.end = fromIsoDate(value.toString(), true);
    else if (field == u"type") {
        if (const auto type = SmartCondition::typeFromName(value.toString()); type && *type != SmartCondition::Type::Group) {
            const bool negated = c.negated;
            c = SmartCondition{*type};
            c.negated = negated;
        }
    } else
        return;
    changed();
}

QString SmartAlbumBuilder::save()
{
    if (!canSave())
        return {};
    try {
        auto &db = m_session->store().db();
        if (m_albumId.isEmpty())
            m_albumId = store::Organize::addRuleSmartAlbum(db, m_name.trimmed(), m_rule);
        else
            store::Organize::updateSmartAlbumRule(db, m_albumId, m_name.trimmed(), m_rule);
    } catch (const store::SqlError &error) {
        qCWarning(lcSmartBuilder) << error.message();
        return {};
    }
    return m_albumId;
}

void SmartAlbumBuilder::changed()
{
    if (m_rule.needsCamera())
        readCameraDetails();
    Q_EMIT ruleChanged();
    m_counting = true;
    Q_EMIT countChanged();
    m_debounce.start();
}

void SmartAlbumBuilder::recount()
{
    if (!m_session) {
        m_counting = false;
        Q_EMIT countChanged();
        return;
    }
    const QString path = m_session->databasePath();
    const SmartRule rule = m_rule;
    const auto generation = ++m_generation;
    QtConcurrent::run([path, rule] {
        std::pair<int, QList<FileId>> result{0, {}};
        try {
            result.first = store::Organize::ruleCount(reader(path).db(), rule, &result.second, 12);
        } catch (const store::SqlError &error) {
            qCWarning(lcSmartBuilder) << error.message();
        }
        return result;
    }).then(this, [this, generation](const std::pair<int, QList<FileId>> &result) {
        if (generation != m_generation)
            return;
        m_count = result.first;
        m_firstIds.clear();
        for (const auto id : result.second)
            m_firstIds.append(id);
        m_counting = false;
        Q_EMIT countChanged();
    });
}

// MARK: create-finish — camera details

void SmartAlbumBuilder::readCameraDetails()
{
    if (m_readingCamera || !m_session)
        return;
    auto *insights = core::InsightsService::of(m_session);
    if (!insights)
        return;
    m_readingCamera = true;
    // Counts follow the details as they come in (the rule's tables include them); the note follows the reader.
    connect(insights, &core::InsightsService::progressChanged, this, [this] {
        Q_EMIT cameraChanged();
        if (m_cameras.isEmpty())
            loadVocabulary();
    });
    insights->start();
    Q_EMIT cameraChanged();
}

QString SmartAlbumBuilder::cameraNote() const
{
    if (!m_readingCamera || !m_session || !m_rule.needsCamera())
        return {};
    auto *insights = core::InsightsService::of(m_session);
    if (!insights || insights->total() <= 0 || insights->read() >= insights->total())
        return {};
    return tr("Camera details are read from your server: %1 of %2 photos so far.").arg(insights->read()).arg(insights->total());
}

} // namespace ncp::ui
