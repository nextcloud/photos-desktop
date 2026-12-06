// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SearchModel.h"

#include "domain/CacheImportance.h" // d8-quality
#include "domain/FuzzyMatch.h"
#include "domain/SmartRule.h" // organize
#include "SearchModelsShared.h"
#include "store/Sqlite.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(lcSearchUi) // defined in VocabularyLoader.cpp

using namespace Qt::StringLiterals;
using ncp::domain::SearchFilter;

namespace ncp::ui {

using namespace SearchModelsShared;

namespace {

QString iconFor(const SearchFilter &filter)
{
    using K = SearchFilter::Kind;
    switch (filter.kind) {
    case K::Place:
        return u"place"_s;
    case K::Person:
        return u"people"_s;
    case K::Tag:
        return u"tag"_s;
    case K::Album:
        return u"album"_s;
    case K::DateRange:
        return u"memories"_s;
    case K::Favorites:
        return u"favorite"_s;
    case K::Videos:
        return u"video"_s;
    case K::Photos:
    case K::FileType:
        return u"photo"_s;
    case K::Rating:
        return u"star"_s; // stars, as in the culling view (favourites are hearts)
    case K::Text:
    case K::Label:
        return u"search"_s;
    }
    return u"search"_s;
}

QString kindLabelFor(const SearchFilter &filter)
{
    using K = SearchFilter::Kind;
    switch (filter.kind) {
    case K::Place:
        return QCoreApplication::translate("Search", "Place");
    case K::Person:
        return QCoreApplication::translate("Search", "Person");
    case K::Tag:
        return QCoreApplication::translate("Search", "Tag");
    case K::Album:
        return QCoreApplication::translate("Search", "Album");
    case K::DateRange:
        return QCoreApplication::translate("Search", "Date");
    case K::Favorites:
    case K::Videos:
    case K::Photos:
        return QCoreApplication::translate("Search", "Kind");
    case K::FileType:
        return QCoreApplication::translate("Search", "File type");
    case K::Rating:
        return QCoreApplication::translate("Search", "Rating");
    case K::Label:
        return QCoreApplication::translate("Search", "Shows");
    case K::Text:
        return QCoreApplication::translate("Search", "Words");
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

} // namespace

SearchModel::SearchModel(QObject *parent) : QObject(parent)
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

} // namespace ncp::ui
