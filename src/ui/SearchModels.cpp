// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SearchModels.h"
#include "domain/CacheImportance.h" // d8-quality
#include "store/CacheImportanceStore.h" // d8-quality
#include "domain/SmartRule.h" // organize

#include "domain/FuzzyMatch.h"
#include "store/Sqlite.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QThreadStorage>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcSearchUi, "ncp.ui.search")

using namespace Qt::StringLiterals;
using ncp::domain::SearchFilter;

namespace ncp::ui {

namespace {

/// One read connection per worker thread and database file.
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

QString iconFor(const SearchFilter &filter)
{
    using K = SearchFilter::Kind;
    switch (filter.kind) {
    case K::Place: return u"place"_s;
    case K::Person: return u"people"_s;
    case K::Tag: return u"tag"_s;
    case K::Album: return u"album"_s;
    case K::DateRange: return u"memories"_s;
    case K::Favorites: return u"favorite"_s;
    case K::Videos: return u"video"_s;
    case K::Photos:
    case K::FileType: return u"photo"_s;
    case K::Rating:
        return u"star"_s; // stars, as in the culling view (favourites are hearts)
    case K::Text:
    case K::Label: return u"search"_s;
    }
    return u"search"_s;
}

QString kindLabelFor(const SearchFilter &filter)
{
    using K = SearchFilter::Kind;
    switch (filter.kind) {
    case K::Place: return QCoreApplication::translate("Search", "Place");
    case K::Person: return QCoreApplication::translate("Search", "Person");
    case K::Tag: return QCoreApplication::translate("Search", "Tag");
    case K::Album: return QCoreApplication::translate("Search", "Album");
    case K::DateRange: return QCoreApplication::translate("Search", "Date");
    case K::Favorites:
    case K::Videos:
    case K::Photos: return QCoreApplication::translate("Search", "Kind");
    case K::FileType: return QCoreApplication::translate("Search", "File type");
    case K::Rating: return QCoreApplication::translate("Search", "Rating");
    case K::Label: return QCoreApplication::translate("Search", "Shows");
    case K::Text: return QCoreApplication::translate("Search", "Words");
    }
    return {};
}

QVariantMap chipMap(const SearchFilter &filter)
{
    return {{u"id"_s, filter.id()},
            {u"label"_s, filter.label()},
            {u"kind"_s, filter.kindName()},
            {u"kindLabel"_s, kindLabelFor(filter)},
            {u"icon"_s, iconFor(filter)}};
}

QString filtersJson(const QList<SearchFilter> &filters)
{
    return QString::fromUtf8(QJsonDocument(SearchFilter::toJson(filters)).toJson(QJsonDocument::Compact));
}

QString joinedIds(const QList<qint64> &ids)
{
    QStringList parts;
    parts.reserve(ids.size());
    for (const auto id : ids)
        parts.append(QString::number(id));
    return parts.join(u',');
}

/// Ratings need the culling tags (Apple §15.2), which the index does not hold yet: such chips are left out.
QList<SearchFilter> usable(const QList<SearchFilter> &filters)
{
    QList<SearchFilter> result;
    for (const auto &filter : filters) {
        if (filter.kind != SearchFilter::Kind::Rating)
            result.append(filter);
    }
    return result;
}

} // namespace

// MARK: - VocabularyLoader

VocabularyLoader::VocabularyLoader(QObject *parent)
    : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(1500);
    connect(&m_debounce, &QTimer::timeout, this, &VocabularyLoader::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                static const QSet<QString> watched{u"album"_s, u"place"_s, u"person"_s, u"tag"_s};
                if (m_session && path == m_session->databasePath() && tables.intersects(watched))
                    m_debounce.start();
            });
}

void VocabularyLoader::setSession(core::Session *session)
{
    m_session = session;
    m_vocabulary = {};
    reload();
}

void VocabularyLoader::reload()
{
    if (!m_session)
        return;
    const QString path = m_session->databasePath();
    const auto generation = ++m_generation;
    QtConcurrent::run([path] {
        try {
            return store::Discover::vocabulary(reader(path).db());
        } catch (const store::SqlError &error) {
            qCWarning(lcSearchUi) << "vocabulary:" << error.message();
            return domain::SearchVocabulary{};
        }
    }).then(this, [this, generation](domain::SearchVocabulary vocabulary) {
        if (generation != m_generation)
            return;
        m_vocabulary = std::move(vocabulary);
        Q_EMIT loaded();
    });
}

// MARK: - MemoryModel

MemoryModel::MemoryModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &MemoryModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && tables.contains(u"media"_s))
                    m_debounce.start(m_rows.empty() ? 500 : 4000);
            });
    // On this day changes at midnight.
    m_dayTimer.setInterval(10 * 60 * 1000);
    connect(&m_dayTimer, &QTimer::timeout, this, [this] {
        if (QDate::currentDate() != m_day)
            reload();
    });
    m_dayTimer.start();
}

void MemoryModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void MemoryModel::setLimit(int limit)
{
    if (m_limit == limit)
        return;
    beginResetModel();
    m_limit = limit;
    endResetModel();
    Q_EMIT limitChanged();
    Q_EMIT countChanged();
}

void MemoryModel::reload()
{
    if (!m_session) {
        beginResetModel();
        m_rows.clear();
        endResetModel();
        Q_EMIT countChanged();
        return;
    }
    m_day = QDate::currentDate();
    const QString path = m_session->databasePath();
    const auto generation = ++m_generation;
    QtConcurrent::run([path] {
        std::vector<Row> rows;
        try {
            auto &db = reader(path).db();
            const auto items = store::Discover::memoryItems(db);
            const domain::CalendarContext calendar;
            std::vector<domain::Memory> memories = domain::Memories::onThisDay(items, QDateTime::currentDateTime(), calendar);
            if (auto recap = domain::Memories::yearRecap(items, std::nullopt, calendar))
                memories.push_back(std::move(*recap));
            for (auto &trip : domain::Memories::trips(items, calendar))
                memories.push_back(std::move(trip));
            QList<qint64> covers;
            for (const auto &memory : memories)
                covers.append(memory.cover);
            QHash<qint64, QString> etags;
            if (!covers.isEmpty()) {
                auto s = db.prepare(u"SELECT fileId, etag FROM media WHERE fileId IN ("_s + store::idList(covers) + u')');
                while (s.step())
                    etags.insert(s.int64(0), s.text(1));
            }
            for (auto &memory : memories) {
                Row row;
                row.subtitle = domain::Memories::dateLine(memory, calendar).value_or(QString());
                row.coverEtag = etags.value(memory.cover);
                row.memory = std::move(memory);
                rows.push_back(std::move(row));
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcSearchUi) << "memories:" << error.message();
        }
        return rows;
    }).then(this, [this, generation](std::vector<Row> rows) {
        if (generation != m_generation)
            return;
        // d8-quality: memory covers rank high in the preview cache (Apple §18.2.2); rewritten only when they changed.
        if (m_session) {
            QList<FileId> covers;
            for (const Row &row : rows)
                covers.append(row.memory.cover);
            try {
                store::CacheImportanceStore(m_session->store().db()).setRole(domain::CacheImportance::MemoryCover, covers);
            } catch (const store::SqlError &) {
            }
        }
        beginResetModel();
        m_rows = std::move(rows);
        m_loaded = true;
        endResetModel();
        Q_EMIT countChanged();
    });
}

int MemoryModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    const int count = int(m_rows.size());
    return m_limit > 0 ? std::min(count, m_limit) : count;
}

QVariant MemoryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount())
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case MemoryIdRole: return row.memory.id;
    case Qt::DisplayRole:
    case TitleRole: return row.memory.title;
    case SubtitleRole: return row.subtitle;
    case KindRole: return row.memory.kindName();
    case CoverRole: return row.memory.cover;
    case CoverEtagRole: return row.coverEtag;
    case ItemCountRole: return int(row.memory.items.size());
    case FileIdsRole: return joinedIds(row.memory.items);
    }
    return {};
}

QHash<int, QByteArray> MemoryModel::roleNames() const
{
    return {{MemoryIdRole, "memoryId"}, {TitleRole, "title"},         {SubtitleRole, "subtitle"},
            {KindRole, "kind"},         {CoverRole, "cover"},         {CoverEtagRole, "coverEtag"},
            {ItemCountRole, "itemCount"}, {FileIdsRole, "fileIds"}};
}

QVariantMap MemoryModel::toMap(const Row &row) const
{
    return {{u"memoryId"_s, row.memory.id},
            {u"title"_s, row.memory.title},
            {u"subtitle"_s, row.subtitle},
            {u"kind"_s, row.memory.kindName()},
            {u"cover"_s, row.memory.cover},
            {u"coverEtag"_s, row.coverEtag},
            {u"itemCount"_s, int(row.memory.items.size())},
            {u"fileIds"_s, joinedIds(row.memory.items)}};
}

QVariantMap MemoryModel::get(int row) const
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    return toMap(m_rows[size_t(row)]);
}

QVariantMap MemoryModel::memory(const QString &memoryId) const
{
    for (const auto &row : m_rows) {
        if (row.memory.id == memoryId)
            return toMap(row);
    }
    return {};
}

int MemoryModel::countOf(const QString &kind) const
{
    return int(std::count_if(m_rows.begin(), m_rows.end(), [&](const Row &row) { return row.memory.kindName() == kind; }));
}

QString MemoryModel::albumName(const QString &memoryId) const
{
    QSet<QString> existing;
    if (m_session) {
        for (const auto &album : m_session->store().albums(AlbumKind::Own))
            existing.insert(album.title);
    }
    for (const auto &row : m_rows) {
        if (row.memory.id == memoryId)
            return domain::Memories::albumName(row.memory, existing);
    }
    return {};
}

// MARK: - SearchModel

SearchModel::SearchModel(QObject *parent)
    : QObject(parent)
{
    connect(&m_vocabulary, &VocabularyLoader::loaded, this, &SearchModel::update);
}

void SearchModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    m_vocabulary.setSession(session);
    Q_EMIT sessionChanged();
    update();
}

void SearchModel::setText(const QString &text)
{
    if (m_text == text)
        return;
    m_text = text;
    Q_EMIT textChanged();
    update();
}

domain::SearchDates::Context SearchModel::context() const
{
    domain::SearchDates::Context context;
    context.now = QDateTime::currentDateTime();
    return context;
}

void SearchModel::update()
{
    const auto vocabulary = m_vocabulary.vocabulary();
    m_suggestions.clear();
    for (const auto &filter : domain::SearchSuggestions::suggestions(m_text, vocabulary, context())) {
        if (filter.kind != SearchFilter::Kind::Text && !m_chips.contains(filter))
            m_suggestions.append(filter);
    }
    m_understood = domain::NaturalSearch::interpret(m_text, vocabulary, context());
    m_understood.filters = usable(m_understood.filters);
    Q_EMIT suggestionsChanged();
    Q_EMIT queryChanged();
}

QVariantList SearchModel::chips() const
{
    QVariantList list;
    for (const auto &chip : m_chips)
        list.append(chipMap(chip));
    return list;
}

QVariantList SearchModel::suggestions() const
{
    QVariantList list;
    for (const auto &filter : m_suggestions)
        list.append(chipMap(filter));
    return list;
}

QVariantList SearchModel::understood() const
{
    // Shown when the words say more than a single name the suggestions already offer.
    if (!m_understood.isStructured())
        return {};
    if (m_understood.filters.size() == 1 && m_suggestions.contains(m_understood.filters.first()))
        return {};
    QVariantList list;
    for (const auto &filter : m_understood.filters)
        list.append(chipMap(filter));
    return list;
}

QList<SearchFilter> SearchModel::filters() const
{
    QList<SearchFilter> result = m_chips;
    if (m_text.trimmed().isEmpty())
        return result;
    // Words that were understood search as their chips at once; other words as free text.
    const auto words = m_understood.isStructured() ? m_understood.filters : QList{SearchFilter::text(m_text.trimmed())};
    for (const auto &filter : words) {
        if (!result.contains(filter))
            result.append(filter);
    }
    return result;
}

QString SearchModel::queryKey() const
{
    return hasQuery() ? filtersJson(filters()) : QString();
}

QString SearchModel::summary() const
{
    QStringList labels;
    for (const auto &filter : filters())
        labels.append(filter.label());
    return labels.join(u" · "_s);
}

void SearchModel::addChip(const SearchFilter &filter)
{
    using K = SearchFilter::Kind;
    // One date, one media kind: a new one replaces the old.
    auto sameGroup = [&](const SearchFilter &other) {
        if (filter.kind == K::DateRange)
            return other.kind == K::DateRange;
        if (filter.kind == K::Videos || filter.kind == K::Photos)
            return other.kind == K::Videos || other.kind == K::Photos;
        return false;
    };
    m_chips.removeIf(sameGroup);
    if (!m_chips.contains(filter))
        m_chips.append(filter);
}

void SearchModel::addSuggestion(int index)
{
    if (index < 0 || index >= m_suggestions.size())
        return;
    addChip(m_suggestions[index]);
    m_text.clear();
    Q_EMIT textChanged();
    Q_EMIT textConsumed();
    Q_EMIT chipsChanged();
    update();
}

bool SearchModel::applyUnderstood()
{
    if (!m_understood.isStructured())
        return false;
    for (const auto &filter : m_understood.filters)
        addChip(filter);
    m_text.clear();
    Q_EMIT textChanged();
    Q_EMIT textConsumed();
    Q_EMIT chipsChanged();
    update();
    return true;
}

void SearchModel::removeChip(int index)
{
    if (index < 0 || index >= m_chips.size())
        return;
    m_chips.removeAt(index);
    Q_EMIT chipsChanged();
    update();
}

void SearchModel::clear()
{
    m_chips.clear();
    m_text.clear();
    Q_EMIT textChanged();
    Q_EMIT chipsChanged();
    update();
}

void SearchModel::setFiltersJson(const QString &json)
{
    m_chips = usable(SearchFilter::listFromJson(QJsonDocument::fromJson(json.toUtf8()).array()));
    // Free text of a saved search goes back into the field.
    QString text;
    m_chips.removeIf([&](const SearchFilter &f) {
        if (f.kind != SearchFilter::Kind::Text)
            return false;
        text = f.name;
        return true;
    });
    m_text = text;
    Q_EMIT textChanged();
    Q_EMIT chipsChanged();
    update();
}

QString SearchModel::suggestedName() const
{
    return summary();
}

QString SearchModel::saveSmartAlbum(const QString &name)
{
    if (!m_session || name.trimmed().isEmpty() || filters().isEmpty())
        return {};
    try {
        return store::Discover::addSmartAlbum(m_session->store().db(), name.trimmed(), filters());
    } catch (const store::SqlError &error) {
        qCWarning(lcSearchUi) << "smart album:" << error.message();
        return {};
    }
}

// MARK: - SmartAlbumModel

SmartAlbumModel::SmartAlbumModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_debounce.setSingleShot(true);
    connect(&m_debounce, &QTimer::timeout, this, &SmartAlbumModel::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (m_session && path == m_session->databasePath() && tables.contains(u"smartAlbum"_s))
                    m_debounce.start(50);
            });
}

void SmartAlbumModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    reload();
}

void SmartAlbumModel::reload()
{
    beginResetModel();
    m_rows.clear();
    if (m_session) {
        try {
            m_rows = store::Discover::smartAlbums(m_session->store().db());
        } catch (const store::SqlError &error) {
            qCWarning(lcSearchUi) << "smart albums:" << error.message();
        }
    }
    endResetModel();
    Q_EMIT countChanged();
}

int SmartAlbumModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant SmartAlbumModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &row = m_rows[size_t(index.row())];
    switch (role) {
    case SmartAlbumIdRole: return row.id;
    case Qt::DisplayRole:
    case NameRole: return row.name;
    case SummaryRole: {
        // organize: an album made with the rule builder shows its rule.
        if (!row.rules.isEmpty())
            return domain::SmartRule::fromJsonString(row.rules).summary();
        QStringList labels;
        for (const auto &filter : row.filters)
            labels.append(filter.label());
        return labels.join(u" · "_s);
    }
    case FiltersJsonRole: return !row.rules.isEmpty() ? row.rules : filtersJson(row.filters); // organize: rule albums
    }
    return {};
}

QHash<int, QByteArray> SmartAlbumModel::roleNames() const
{
    return {{SmartAlbumIdRole, "smartAlbumId"}, {NameRole, "name"}, {SummaryRole, "summary"}, {FiltersJsonRole, "filtersJson"}};
}

QVariantMap SmartAlbumModel::get(const QString &id) const
{
    for (int i = 0; i < int(m_rows.size()); ++i) {
        if (m_rows[size_t(i)].id == id) {
            const auto idx = index(i);
            return {{u"smartAlbumId"_s, id},
                    {u"name"_s, data(idx, NameRole)},
                    {u"summary"_s, data(idx, SummaryRole)},
                    {u"filtersJson"_s, data(idx, FiltersJsonRole)}};
        }
    }
    return {};
}

void SmartAlbumModel::rename(const QString &id, const QString &name)
{
    if (m_session && !name.trimmed().isEmpty())
        store::Discover::renameSmartAlbum(m_session->store().db(), id, name.trimmed());
}

void SmartAlbumModel::remove(const QString &id)
{
    if (m_session)
        store::Discover::removeSmartAlbum(m_session->store().db(), id);
}

// MARK: - CommandPaletteModel

using PaletteItem = domain::CommandPalette::Item;
using PaletteKind = domain::CommandPalette::Kind;

CommandPaletteModel::CommandPaletteModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

void CommandPaletteModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    loadRecents();
    Q_EMIT sessionChanged();
    refresh();
}

void CommandPaletteModel::setQuery(const QString &query)
{
    if (m_query == query)
        return;
    m_query = query;
    Q_EMIT queryChanged();
    rerank();
}

void CommandPaletteModel::setHasSelection(bool value)
{
    if (m_hasSelection == value)
        return;
    m_hasSelection = value;
    Q_EMIT queryChanged();
    rerank();
}

void CommandPaletteModel::setCommands(const QVariantList &commands)
{
    m_commands.clear();
    for (const auto &value : commands) {
        const auto map = value.toMap();
        PaletteItem item;
        const QString kind = map.value(u"kind"_s).toString();
        item.kind = kind == u"destination" ? PaletteKind::Destination
                    : kind == u"settings"  ? PaletteKind::Settings
                                           : PaletteKind::Command;
        item.id = kind + u':' + map.value(u"id"_s).toString();
        item.title = map.value(u"title"_s).toString().remove(u'&');
        item.subtitle = map.value(u"subtitle"_s).toString();
        item.icon = map.value(u"icon"_s).toString();
        item.keywords = map.value(u"keywords"_s).toStringList();
        item.needsSelection = map.value(u"needsSelection"_s).toBool();
        item.action = QJsonObject{{u"type"_s, kind}, {u"id"_s, map.value(u"id"_s).toString()}};
        if (!item.title.isEmpty())
            m_commands.append(item);
    }
    rerank();
}

void CommandPaletteModel::refresh()
{
    if (!m_session) {
        m_library.clear();
        rerank();
        return;
    }
    const QString path = m_session->databasePath();
    const auto generation = ++m_generation;
    struct Loaded
    {
        domain::SearchVocabulary vocabulary;
        QList<std::pair<int, int>> years;
        std::vector<store::Discover::SmartAlbum> smartAlbums;
    };
    QtConcurrent::run([path] {
        Loaded loaded;
        try {
            auto &db = reader(path).db();
            loaded.vocabulary = store::Discover::vocabulary(db);
            loaded.years = store::Discover::years(db);
            loaded.smartAlbums = store::Discover::smartAlbums(db);
        } catch (const store::SqlError &error) {
            qCWarning(lcSearchUi) << "palette:" << error.message();
        }
        return loaded;
    }).then(this, [this, generation](Loaded loaded) {
        if (generation != m_generation)
            return;
        m_vocabulary = loaded.vocabulary;
        m_library.clear();
        auto make = [](const QString &id, const QString &title, PaletteKind kind, const QString &icon, const QJsonObject &action,
                       const QString &subtitle = {}) {
            PaletteItem item;
            item.id = id;
            item.title = title;
            item.kind = kind;
            item.icon = icon;
            item.action = action;
            item.subtitle = subtitle;
            return item;
        };
        for (const auto &album : loaded.vocabulary.albums) {
            m_library.append(make(u"album:"_s + album.id, album.title, PaletteKind::Album, u"album"_s,
                                  {{u"type"_s, u"album"_s}, {u"albumId"_s, album.id}, {u"title"_s, album.title}}));
        }
        for (const auto &smart : loaded.smartAlbums) {
            m_library.append(make(u"smart:"_s + smart.id, smart.name, PaletteKind::Album, u"search"_s,
                                  {{u"type"_s, u"smartAlbum"_s}, {u"id"_s, smart.id}, {u"name"_s, smart.name}},
                                  tr("Smart Album")));
        }
        for (const auto &place : loaded.vocabulary.places.mid(0, 2000)) {
            m_library.append(make(u"place:"_s + place, place, PaletteKind::Place, u"place"_s,
                                  {{u"type"_s, u"place"_s}, {u"name"_s, place}}));
        }
        auto searchFor = [](const SearchFilter &filter) {
            return QJsonObject{{u"type"_s, u"search"_s}, {u"filters"_s, SearchFilter::toJson({filter})}};
        };
        for (const auto &person : loaded.vocabulary.people)
            m_library.append(make(u"person:"_s + person, person, PaletteKind::Person, u"people"_s, searchFor(SearchFilter::person(person))));
        for (const auto &tag : loaded.vocabulary.tags) {
            m_library.append(make(u"tag:"_s + QString::number(tag.id), tag.name, PaletteKind::Tag, u"tag"_s,
                                  searchFor(SearchFilter::tag(tag.id, tag.name))));
        }
        domain::SearchDates::Context context;
        for (const auto &[year, count] : loaded.years) {
            const auto range = domain::SearchDates::yearRange(year, context);
            if (!range)
                continue;
            const auto filter = SearchFilter::dateRange(double(range->first.toSecsSinceEpoch()),
                                                        double(range->second.toSecsSinceEpoch()), QString::number(year));
            m_library.append(make(u"year:"_s + QString::number(year), QString::number(year), PaletteKind::Year, u"memories"_s,
                                  searchFor(filter), tr("%n item(s)", nullptr, count)));
        }
        rerank();
    });
}

void CommandPaletteModel::rerank()
{
    std::optional<domain::NaturalSearch::Interpretation> interpretation;
    QList<PaletteItem> extra;
    const QString trimmed = m_query.trimmed();
    if (!trimmed.isEmpty()) {
        domain::SearchDates::Context context;
        auto understood = domain::NaturalSearch::interpret(trimmed, m_vocabulary, context);
        understood.filters = usable(understood.filters);
        interpretation = understood;
        // "add to Summer": the selection into the best matching albums (at most 5).
        if (const auto intent = domain::CommandPalette::intent(trimmed);
            intent && intent->type == domain::CommandPalette::Intent::Type::AddToAlbum) {
            const QStringList typed = domain::FuzzyMatch::words(intent->album);
            QList<std::pair<PaletteItem, double>> scored;
            for (const auto &album : m_vocabulary.albums) {
                if (!album.id.startsWith(u"own:"))
                    continue;
                if (const auto score = domain::FuzzyMatch::scoreWords(typed, album.title)) {
                    PaletteItem item;
                    item.id = u"addto:"_s + album.id;
                    item.title = tr("Add to “%1”").arg(album.title);
                    item.icon = u"add"_s;
                    item.kind = PaletteKind::Command;
                    item.needsSelection = true;
                    item.keywords = {intent->album};
                    item.action = {{u"type"_s, u"addToAlbum"_s}, {u"albumId"_s, album.id}, {u"title"_s, album.title}};
                    scored.append({item, *score});
                }
            }
            std::stable_sort(scored.begin(), scored.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
            for (int i = 0; i < std::min<int>(5, int(scored.size())); ++i)
                extra.append(scored[i].first);
        }
    }
    auto rows = domain::CommandPalette::rank(m_query, m_commands + m_library, m_recents, m_hasSelection, interpretation, extra);
    if (!trimmed.isEmpty()) {
        // The last entry always searches for the words.
        auto last = domain::CommandPalette::searchItem({SearchFilter::text(trimmed)}, tr("Search Photos for “%1”").arg(trimmed));
        if (rows.size() >= domain::CommandPalette::limit)
            rows.removeLast();
        rows.append(last);
    }
    beginResetModel();
    m_rows = rows;
    endResetModel();
    Q_EMIT countChanged();
}

int CommandPaletteModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant CommandPaletteModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= int(m_rows.size()))
        return {};
    const auto &item = m_rows[index.row()];
    switch (role) {
    case ItemIdRole: return item.id;
    case Qt::DisplayRole:
    case TitleRole: return item.title;
    case SubtitleRole: return item.subtitle;
    case IconRole: return item.icon.isEmpty() ? u"forward"_s : item.icon;
    case KindRole: return int(item.kind);
    case KindLabelRole:
        switch (item.kind) {
        case PaletteKind::Search: return tr("Search");
        case PaletteKind::Command: return tr("Command");
        case PaletteKind::Destination: return tr("Go to");
        case PaletteKind::Album: return tr("Album");
        case PaletteKind::Person: return tr("Person");
        case PaletteKind::Place: return tr("Place");
        case PaletteKind::Tag: return tr("Tag");
        case PaletteKind::Year: return tr("Year");
        case PaletteKind::Settings: return tr("Settings");
        }
        return {};
    }
    return {};
}

QHash<int, QByteArray> CommandPaletteModel::roleNames() const
{
    return {{ItemIdRole, "itemId"}, {TitleRole, "title"}, {SubtitleRole, "subtitle"},
            {IconRole, "iconId"},   {KindRole, "kind"},   {KindLabelRole, "kindLabel"}};
}

QString CommandPaletteModel::recentsPath() const
{
    return m_session ? m_session->dataDirectory() + u"/palette-recents.json"_s : QString();
}

void CommandPaletteModel::loadRecents()
{
    m_recents.clear();
    QFile file(recentsPath());
    if (file.open(QIODevice::ReadOnly)) {
        for (const auto &value : QJsonDocument::fromJson(file.readAll()).array())
            m_recents.append(value.toString());
    }
}

QVariantMap CommandPaletteModel::activate(int row)
{
    if (row < 0 || row >= int(m_rows.size()))
        return {};
    const auto &item = m_rows[row];
    // Searches for typed words and selection commands are not worth remembering.
    if (item.kind != PaletteKind::Search && !item.needsSelection && m_session) {
        m_recents = domain::CommandPalette::remembering(item.id, m_recents);
        QSaveFile file(recentsPath());
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(QJsonArray::fromStringList(m_recents)).toJson(QJsonDocument::Compact));
            file.commit();
        }
    }
    QVariantMap action = item.action.toVariantMap();
    if (item.kind == PaletteKind::Search) {
        action[u"filtersJson"_s] = QString::fromUtf8(QJsonDocument(item.action[u"filters"].toArray()).toJson(QJsonDocument::Compact));
        action[u"title"_s] = item.title;
    }
    if (action.value(u"type"_s).toString() == u"search" && !action.contains(u"filtersJson"_s))
        action[u"filtersJson"_s] = QString::fromUtf8(QJsonDocument(item.action[u"filters"].toArray()).toJson(QJsonDocument::Compact));
    return action;
}

} // namespace ncp::ui
