// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CommandPaletteModel.h"

#include "domain/CacheImportance.h" // d8-quality
#include "domain/FuzzyMatch.h"
#include "domain/SmartRule.h" // organize
#include "SearchModelsShared.h"
#include "store/Readers.h"
#include "store/Sqlite.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QtConcurrent/QtConcurrentRun>

Q_DECLARE_LOGGING_CATEGORY(lcSearchUi) // defined in VocabularyLoader.cpp

using namespace Qt::StringLiterals;
using ncp::domain::SearchFilter;

namespace ncp::ui {

using namespace SearchModelsShared;

using PaletteItem = domain::CommandPalette::Item;
using PaletteKind = domain::CommandPalette::Kind;

CommandPaletteModel::CommandPaletteModel(QObject *parent) : QAbstractListModel(parent) {}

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
            auto &db = store::threadReader(path).db();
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
        auto make = [](const QString &id, const QString &title, PaletteKind kind, const QString &icon,
                       const QJsonObject &action, const QString &subtitle = {}) {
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
            m_library.append(make(u"person:"_s + person, person, PaletteKind::Person, u"people"_s,
                                  searchFor(SearchFilter::person(person))));
        for (const auto &tag : loaded.vocabulary.tags) {
            m_library.append(make(u"tag:"_s + QString::number(tag.id), tag.name, PaletteKind::Tag, u"tag"_s,
                                  searchFor(SearchFilter::tag(tag.id, tag.name))));
        }
        domain::SearchDates::Context context;
        for (const auto &[year, count] : loaded.years) {
            const auto range = domain::SearchDates::yearRange(year, context);
            if (!range)
                continue;
            const auto filter =
                SearchFilter::dateRange(double(range->first.toSecsSinceEpoch()),
                                        double(range->second.toSecsSinceEpoch()), QString::number(year));
            m_library.append(make(u"year:"_s + QString::number(year), QString::number(year), PaletteKind::Year,
                                  u"memories"_s, searchFor(filter), tr("%n item(s)", nullptr, count)));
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
            std::stable_sort(scored.begin(), scored.end(),
                             [](const auto &a, const auto &b) { return a.second > b.second; });
            for (int i = 0; i < std::min<int>(5, int(scored.size())); ++i)
                extra.append(scored[i].first);
        }
    }
    auto rows =
        domain::CommandPalette::rank(m_query, m_commands + m_library, m_recents, m_hasSelection, interpretation, extra);
    if (!trimmed.isEmpty()) {
        // The last entry always searches for the words.
        auto last = domain::CommandPalette::searchItem({SearchFilter::text(trimmed)},
                                                       tr("Search Photos for “%1”").arg(trimmed));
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
    case ItemIdRole:
        return item.id;
    case Qt::DisplayRole:
    case TitleRole:
        return item.title;
    case SubtitleRole:
        return item.subtitle;
    case IconRole:
        return item.icon.isEmpty() ? u"forward"_s : item.icon;
    case KindRole:
        return int(item.kind);
    case KindLabelRole:
        switch (item.kind) {
        case PaletteKind::Search:
            return tr("Search");
        case PaletteKind::Command:
            return tr("Command");
        case PaletteKind::Destination:
            return tr("Go to");
        case PaletteKind::Album:
            return tr("Album");
        case PaletteKind::Person:
            return tr("Person");
        case PaletteKind::Place:
            return tr("Place");
        case PaletteKind::Tag:
            return tr("Tag");
        case PaletteKind::Year:
            return tr("Year");
        case PaletteKind::Settings:
            return tr("Settings");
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
        action[u"filtersJson"_s] =
            QString::fromUtf8(QJsonDocument(item.action[u"filters"].toArray()).toJson(QJsonDocument::Compact));
        action[u"title"_s] = item.title;
    }
    if (action.value(u"type"_s).toString() == u"search" && !action.contains(u"filtersJson"_s))
        action[u"filtersJson"_s] =
            QString::fromUtf8(QJsonDocument(item.action[u"filters"].toArray()).toJson(QJsonDocument::Compact));
    return action;
}

} // namespace ncp::ui
