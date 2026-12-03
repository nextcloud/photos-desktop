// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/NaturalSearch.swift, SearchSuggestions.swift.

#include "NaturalSearch.h"

#include "FuzzyMatch.h"

#include <QHash>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::domain {

namespace NaturalSearch {

namespace {

const QSet<QString> favoriteWords{u"favorite"_s, u"favorites"_s, u"favourite"_s, u"favourites"_s, u"faves"_s, u"fave"_s,
                                  u"fav"_s,      u"favs"_s,      u"loved"_s,     u"hearted"_s,    u"liked"_s};
const QSet<QString> videoWords{u"video"_s, u"videos"_s, u"movie"_s, u"movies"_s, u"clip"_s,
                               u"clips"_s, u"film"_s,   u"films"_s, u"footage"_s};
const QSet<QString> stillWords{u"still"_s, u"stills"_s};
const QSet<QString> personPrepositions{u"with"_s, u"of"_s, u"featuring"_s, u"and"_s};
const QSet<QString> placePrepositions{u"in"_s, u"at"_s, u"from"_s, u"near"_s, u"around"_s, u"to"_s};

/// "5 stars", "5-star", "five star", "4+ stars", "★★★", "rated 3", "3 stars or more", "at least 4 stars".
std::optional<std::pair<int, int>> rating(const QStringList &words, int index)
{
    const QString &word = words[index];
    if (!word.isEmpty() &&
        std::all_of(word.begin(), word.end(), [](QChar c) { return c == QChar(0x2605) || c == u'*' || c == u'+'; }) &&
        std::any_of(word.begin(), word.end(), [](QChar c) { return c != u'+'; })) {
        const int stars = int(word.size() - word.count(u'+'));
        if (stars >= 1 && stars <= 5)
            return std::pair{stars, 1};
        return std::nullopt;
    }
    int start = index;
    int length = 0;
    if (word == u"rated" && index + 1 < words.size()) {
        const auto n = SearchDates::number(words[index + 1]);
        if (n && *n >= 1 && *n <= 5) {
            int used = 2;
            if (index + 2 < words.size() && (words[index + 2] == u"star" || words[index + 2] == u"stars"))
                used = 3;
            return std::pair{*n, used};
        }
    }
    if (word == u"at" && index + 2 < words.size() && words[index + 1] == u"least") {
        start = index + 2;
        length = 2;
    }
    if (start >= words.size())
        return std::nullopt;
    const QString &first = words[start];
    QString compact = first;
    compact.replace(u"-stars"_s, QString()).replace(u"-star"_s, QString());
    const QString digits = compact.endsWith(u'+') ? compact.chopped(1) : compact;
    const auto n = SearchDates::number(digits);
    if (!n || *n < 1 || *n > 5 || digits == u"a" || digits == u"an")
        return std::nullopt;
    if (first.endsWith(u"-star") || first.endsWith(u"-stars"))
        return std::pair{*n, length + 1};
    if (start + 1 >= words.size())
        return std::nullopt;
    const QString &next = words[start + 1];
    if (next != u"star" && next != u"stars" && next != QString(QChar(0x2605)))
        return std::nullopt;
    length += 2;
    // "3 stars or more", "3 stars or better", "3 stars and up".
    static const QSet<QString> more{u"more"_s, u"better"_s, u"up"_s, u"above"_s};
    if (start + 3 < words.size() && (words[start + 2] == u"or" || words[start + 2] == u"and") && more.contains(words[start + 3]))
        length += 2;
    return std::pair{*n, length};
}

/// "photos only", "only photos", "still photos", "stills", "no videos".
std::optional<int> stillPhotos(const QStringList &words, int index)
{
    static const QSet<QString> photoWords{u"photos"_s, u"photo"_s, u"pictures"_s, u"pics"_s, u"images"_s};
    const QString &word = words[index];
    const bool hasNext = index + 1 < words.size();
    if (stillWords.contains(word))
        return hasNext && photoWords.contains(words[index + 1]) ? 2 : 1;
    if (word == u"only" && hasNext && photoWords.contains(words[index + 1]))
        return 2;
    if (photoWords.contains(word) && hasNext && words[index + 1] == u"only")
        return 2;
    if (word == u"no" && hasNext && videoWords.contains(words[index + 1]))
        return 2;
    return std::nullopt;
}

/// The names the library knows, by their first word.
class NameIndex
{
public:
    enum class Kind { Person, Place, Tag, Album };
    struct Entry
    {
        QStringList words;
        SearchFilter filter;
        Kind kind;
    };

    explicit NameIndex(const SearchVocabulary &vocabulary)
    {
        m_labels = commonLabels();
        for (const auto &label : vocabulary.labels)
            m_labels.insert(FuzzyMatch::fold(label));
        QHash<QString, QStringList> firstNames;
        QStringList firstNameOrder;
        for (const auto &person : vocabulary.people) {
            insert(person, SearchFilter::person(person), Kind::Person);
            const auto words = FuzzyMatch::words(person);
            if (words.size() > 1) {
                if (!firstNames.contains(words.first()))
                    firstNameOrder.append(words.first());
                firstNames[words.first()].append(person);
            }
        }
        // A first name stands for the person when only one person has it.
        for (const auto &first : firstNameOrder) {
            const auto &people = firstNames[first];
            const auto existing = m_byFirstWord.value(first);
            const bool single = std::any_of(existing.begin(), existing.end(), [](const Entry &e) { return e.words.size() == 1; });
            if (people.size() == 1 && !single)
                m_byFirstWord[first].append(Entry{{first}, SearchFilter::person(people.first()), Kind::Person});
        }
        for (const auto &place : vocabulary.places)
            insert(place, SearchFilter::place(place), Kind::Place);
        for (const auto &tag : vocabulary.tags)
            insert(tag.name, SearchFilter::tag(tag.id, tag.name), Kind::Tag);
        for (const auto &album : vocabulary.albums)
            insert(album.title, SearchFilter::album(album.id, album.title), Kind::Album);
    }

    /// The longest known name at `index`. Albums only right after or before the word "album".
    std::optional<std::pair<SearchFilter, int>> match(const QStringList &typed, int index, const QString &previous) const
    {
        // Names are compared word by word without punctuation: "anna's" → "anna", "são" → "sao".
        QStringList words;
        for (int i = index; i < typed.size(); ++i)
            words.append(FuzzyMatch::words(withoutPossessive(typed[i])).join(u' '));
        if (words.isEmpty() || words.first().isEmpty())
            return std::nullopt;
        const bool afterAlbum = previous == u"album" || previous == u"albums";
        auto isAlbumWord = [&](int i) { return i < typed.size() && (typed[i] == u"album" || typed[i] == u"albums"); };
        QList<Entry> candidates;
        const auto bucket = m_byFirstWord.value(words.first().section(u' ', 0, 0));
        for (const auto &entry : bucket) {
            if (entry.words.size() > words.size())
                continue;
            // An album counts only next to the word "album" ("Lisbon 2025" the album must not hide Lisbon the place).
            if (entry.kind == Kind::Album && !afterAlbum && !isAlbumWord(index + int(entry.words.size())))
                continue;
            QStringList flat;
            for (int i = 0; i < entry.words.size(); ++i)
                flat += words[i].split(u' ', Qt::SkipEmptyParts);
            if (flat == entry.words)
                candidates.append(entry);
        }
        if (candidates.isEmpty())
            return std::nullopt;
        qsizetype longest = 0;
        for (const auto &c : candidates)
            longest = std::max(longest, c.words.size());
        const bool beforeAlbum = isAlbumWord(index + int(longest));
        auto rank = [&](const Entry &entry) {
            switch (entry.kind) {
            case Kind::Album: return afterAlbum || beforeAlbum ? -1 : 100;
            case Kind::Person: return personPrepositions.contains(previous) ? 0 : 1;
            case Kind::Place: return placePrepositions.contains(previous) ? 0 : 2;
            case Kind::Tag: return 3;
            }
            return 100;
        };
        const Entry *chosen = nullptr;
        for (const auto &c : candidates) {
            if (c.words.size() == longest && (!chosen || rank(c) < rank(*chosen)))
                chosen = &c;
        }
        if (!chosen || rank(*chosen) >= 100)
            return std::nullopt;
        // "summer album": the word "album" goes with it.
        const int length = int(longest) + (chosen->kind == Kind::Album && beforeAlbum ? 1 : 0);
        return std::pair{chosen->filter, length};
    }

    /// Whether a name wins over a date at the same place: an album next to the word "album", a person after "with"
    /// ("with Jan", not January), a place after "in", or a name that is longer.
    static bool wins(const SearchFilter &filter, int length, const std::optional<SearchDates::Match> &date,
                     const QString &previous)
    {
        if (!date)
            return true;
        if (length > date->length)
            return true;
        switch (filter.kind) {
        case SearchFilter::Kind::Album: return true;
        case SearchFilter::Kind::Person: return personPrepositions.contains(previous);
        case SearchFilter::Kind::Place: return placePrepositions.contains(previous);
        default: return false;
        }
    }

    /// The label a word stands for: itself or its singular, when photos are known to show it.
    std::optional<QString> label(const QString &word) const
    {
        if (m_labels.contains(word))
            return word;
        const QString one = singular(word);
        if (m_labels.contains(one))
            return one;
        return std::nullopt;
    }

private:
    void insert(const QString &name, const SearchFilter &filter, Kind kind)
    {
        const auto words = FuzzyMatch::words(name);
        if (words.isEmpty())
            return;
        m_byFirstWord[words.first()].append(Entry{words, filter, kind});
    }

    QHash<QString, QList<Entry>> m_byFirstWord;
    QSet<QString> m_labels;
};

} // namespace

bool Interpretation::isStructured() const
{
    return std::any_of(filters.begin(), filters.end(), [](const SearchFilter &f) { return f.isStructured(); });
}

std::optional<QString> Interpretation::text() const
{
    for (const auto &filter : filters) {
        if (filter.kind == SearchFilter::Kind::Text)
            return filter.name;
    }
    return std::nullopt;
}

const QSet<QString> &fillers()
{
    static const QSet<QString> words{
        u"a"_s,       u"an"_s,       u"the"_s,    u"of"_s,     u"with"_s,     u"and"_s,     u"&"_s,       u"at"_s,
        u"in"_s,      u"on"_s,       u"from"_s,   u"during"_s, u"near"_s,     u"around"_s,  u"by"_s,      u"my"_s,
        u"our"_s,     u"me"_s,       u"us"_s,     u"show"_s,   u"find"_s,     u"all"_s,     u"any"_s,     u"some"_s,
        u"photos"_s,  u"photo"_s,    u"pictures"_s, u"picture"_s, u"pics"_s,  u"pic"_s,     u"images"_s,  u"image"_s,
        u"shots"_s,   u"shot"_s,     u"taken"_s,  u"that"_s,   u"which"_s,    u"were"_s,    u"was"_s,     u"is"_s,
        u"are"_s,     u"to"_s,       u"for"_s,    u"where"_s,  u"when"_s,     u"who"_s,     u"while"_s,   u"having"_s,
        u"had"_s,     u"has"_s,      u"doing"_s,  u"being"_s,  u"together"_s, u"everything"_s, u"stuff"_s, u"things"_s,
        u"or"_s,
    };
    return words;
}

const QSet<QString> &commonLabels()
{
    static const QSet<QString> words{
        u"animal"_s,   u"baby"_s,      u"beach"_s,     u"bicycle"_s,    u"bike"_s,      u"bird"_s,      u"boat"_s,
        u"book"_s,     u"bridge"_s,    u"building"_s,  u"cake"_s,       u"car"_s,       u"castle"_s,    u"cat"_s,
        u"child"_s,    u"children"_s,  u"church"_s,    u"city"_s,       u"cliff"_s,     u"cloud"_s,     u"clouds"_s,
        u"coast"_s,    u"concert"_s,   u"desert"_s,    u"dog"_s,        u"drink"_s,     u"fireworks"_s, u"flower"_s,
        u"flowers"_s,  u"food"_s,      u"forest"_s,    u"garden"_s,     u"glacier"_s,   u"grass"_s,     u"harbor"_s,
        u"hiking"_s,   u"horse"_s,     u"ice"_s,       u"island"_s,     u"kitchen"_s,   u"lake"_s,      u"landscape"_s,
        u"leaf"_s,     u"leaves"_s,    u"lighthouse"_s, u"monument"_s,  u"moon"_s,      u"mountain"_s,  u"museum"_s,
        u"night"_s,    u"ocean"_s,     u"park"_s,      u"party"_s,      u"pizza"_s,     u"plant"_s,     u"pool"_s,
        u"portrait"_s, u"rain"_s,      u"restaurant"_s, u"river"_s,     u"road"_s,      u"sand"_s,      u"sea"_s,
        u"selfie"_s,   u"screenshot"_s, u"sky"_s,      u"skyline"_s,    u"snow"_s,      u"sport"_s,     u"stadium"_s,
        u"street"_s,   u"sun"_s,       u"sunrise"_s,   u"sunset"_s,     u"swimming"_s,  u"temple"_s,    u"train"_s,
        u"tree"_s,     u"trees"_s,     u"valley"_s,    u"waterfall"_s,  u"water"_s,     u"wedding"_s,   u"wildlife"_s,
        u"window"_s,   u"winter"_s,    u"document"_s,  u"receipt"_s,    u"plane"_s,     u"airplane"_s,  u"aircraft"_s,
        u"skiing"_s,   u"surfing"_s,   u"camping"_s,   u"tent"_s,       u"puppy"_s,     u"kitten"_s,
    };
    return words;
}

QStringList tokens(const QString &query)
{
    QString text = query;
    text.replace(QChar(0x2019), u'\'');
    QStringList result;
    QString current;
    auto flush = [&] {
        static const QString trim = u"\"“”()[].:"_s;
        qsizetype b = 0, e = current.size();
        while (b < e && trim.contains(current[b]))
            ++b;
        while (e > b && trim.contains(current[e - 1]))
            --e;
        if (e > b)
            result.append(current.mid(b, e - b));
        current.clear();
    };
    for (const QChar c : text) {
        if (c.isSpace() || c == u',' || c == u';' || c == u'?' || c == u'!')
            flush();
        else
            current.append(c);
    }
    flush();
    return result;
}

QString withoutPossessive(const QString &word)
{
    if (word.endsWith(u"'s"))
        return word.chopped(2);
    if (word.endsWith(u"s'"))
        return word.chopped(1);
    return word;
}

QString singular(const QString &word)
{
    if (word.size() <= 3)
        return word;
    if (word.endsWith(u"ies"))
        return word.chopped(3) + u'y';
    for (const auto &ending : {u"ches"_s, u"shes"_s, u"sses"_s, u"xes"_s}) {
        if (word.endsWith(ending))
            return word.chopped(2);
    }
    if (word.endsWith(u's') && !word.endsWith(u"ss") && !word.endsWith(u"us"))
        return word.chopped(1);
    return word;
}

Interpretation interpret(const QString &query, const SearchVocabulary &vocabulary, const SearchDates::Context &context)
{
    const QStringList original = tokens(query);
    QStringList words;
    for (const auto &token : original)
        words.append(FuzzyMatch::fold(token));
    QList<SearchFilter> filters;
    QStringList leftover;
    const NameIndex names(vocabulary);
    auto add = [&](const SearchFilter &filter) {
        if (!filters.contains(filter))
            filters.append(filter);
    };
    int index = 0;
    while (index < words.size()) {
        const QString &word = words[index];
        const QString previous = index > 0 ? words[index - 1] : QString();
        // "album Summer": the album, not the season.
        if ((word == u"album" || word == u"albums") && index + 1 < words.size()) {
            if (const auto found = names.match(words, index + 1, word); found && found->first.kind == SearchFilter::Kind::Album) {
                add(found->first);
                index += 1 + found->second;
                continue;
            }
        }
        const auto name = names.match(words, index, previous);
        const auto date = SearchDates::match(words, index, context);
        if (name && (!date || NameIndex::wins(name->first, name->second, date, previous))) {
            add(name->first);
            index += name->second;
            continue;
        }
        if (date) {
            add(date->filter());
            index += date->length;
            continue;
        }
        if (const auto stars = rating(words, index)) {
            filters.removeIf([](const SearchFilter &f) { return f.kind == SearchFilter::Kind::Rating; });
            add(SearchFilter::rating(stars->first));
            index += stars->second;
            continue;
        }
        if (favoriteWords.contains(word)) {
            add(SearchFilter::favorites());
            ++index;
            continue;
        }
        if (videoWords.contains(word)) {
            add(SearchFilter::videos());
            ++index;
            continue;
        }
        if (const auto length = stillPhotos(words, index)) {
            add(SearchFilter::photos());
            index += *length;
            continue;
        }
        if (const auto type = FileTypes::fromWord(word)) {
            add(SearchFilter::fileType(*type));
            ++index;
            continue;
        }
        if (fillers().contains(word) || word.isEmpty()) {
            ++index;
            continue;
        }
        if (const auto label = names.label(word)) {
            add(SearchFilter::label(*label));
            ++index;
            continue;
        }
        leftover.append(original[index]);
        ++index;
    }
    if (!leftover.isEmpty())
        filters.append(SearchFilter::text(leftover.join(u' ')));
    return Interpretation{filters};
}

} // namespace NaturalSearch

namespace SearchSuggestions {

QStringList matches(const QStringList &names, const QString &query)
{
    const QString q = FuzzyMatch::fold(query);
    QStringList prefix, contains;
    for (const auto &name : names) {
        const QString folded = FuzzyMatch::fold(name);
        if (folded.startsWith(q))
            prefix.append(name);
        else if (folded.contains(q))
            contains.append(name);
    }
    prefix.sort(Qt::CaseInsensitive);
    contains.sort(Qt::CaseInsensitive);
    return (prefix + contains).mid(0, perGroup);
}

QList<SearchFilter> dateFilters(const QString &query, const SearchDates::Context &context)
{
    const QStringList words = query.toLower().split(u' ', Qt::SkipEmptyParts);
    const int currentYear = context.currentYear();
    std::optional<int> year;
    std::optional<QString> monthWord;
    for (const auto &word : words) {
        bool ok = false;
        const int value = word.toInt(&ok);
        if (ok && !year && value >= 1900 && value <= currentYear)
            year = value;
        if (!ok && !monthWord)
            monthWord = word;
    }
    std::optional<int> month;
    if (monthWord && monthWord->size() >= 3)
        month = SearchDates::month(*monthWord, context.calendar.locale);
    auto range = [&](int y, std::optional<int> m) -> std::optional<SearchFilter> {
        const auto start = context.calendar.date(y, m.value_or(1), 1);
        if (!start)
            return std::nullopt;
        const QDateTime end = m ? start->addMonths(1) : start->addYears(1);
        const QString label = m ? DateText::monthLabel(*start, context.calendar) : QString::number(y);
        return SearchFilter::dateRange(double(start->toSecsSinceEpoch()), double(end.toSecsSinceEpoch()), label);
    };
    QList<SearchFilter> result;
    if (month) {
        if (year) {
            if (auto f = range(*year, month))
                result.append(*f);
            return result;
        }
        const int currentMonth = context.calendar.month(context.now);
        const int firstYear = *month <= currentMonth ? currentYear : currentYear - 1;
        for (int i = 0; i < 3; ++i) {
            if (auto f = range(firstYear - i, month))
                result.append(*f);
        }
        return result;
    }
    if (year && words.size() == 1) {
        if (auto f = range(*year, std::nullopt))
            result.append(*f);
    }
    return result;
}

QList<SearchFilter> suggestions(const QString &query, const SearchVocabulary &vocabulary, const SearchDates::Context &context)
{
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return {};
    QList<SearchFilter> result = dateFilters(trimmed, context);
    for (const auto &place : matches(vocabulary.places, trimmed))
        result.append(SearchFilter::place(place));
    for (const auto &person : matches(vocabulary.people, trimmed))
        result.append(SearchFilter::person(person));
    QStringList tagNames;
    for (const auto &tag : vocabulary.tags)
        tagNames.append(tag.name);
    for (const auto &name : matches(tagNames, trimmed)) {
        for (const auto &tag : vocabulary.tags) {
            if (tag.name == name) {
                result.append(SearchFilter::tag(tag.id, tag.name));
                break;
            }
        }
    }
    QStringList albumTitles;
    for (const auto &album : vocabulary.albums)
        albumTitles.append(album.title);
    for (const auto &title : matches(albumTitles, trimmed)) {
        for (const auto &album : vocabulary.albums) {
            if (album.title == title) {
                result.append(SearchFilter::album(album.id, album.title));
                break;
            }
        }
    }
    // Kinds and file types for their words ("fav", "vid", "heic").
    const QString folded = FuzzyMatch::fold(trimmed);
    if (folded.size() >= 2) {
        const QList<std::pair<SearchFilter, QStringList>> kinds{
            {SearchFilter::favorites(), {u"favorites"_s, u"favourites"_s, FuzzyMatch::fold(SearchFilter::favorites().label())}},
            {SearchFilter::videos(), {u"videos"_s, FuzzyMatch::fold(SearchFilter::videos().label())}},
            {SearchFilter::photos(), {u"photos"_s, FuzzyMatch::fold(SearchFilter::photos().label())}},
        };
        for (const auto &[filter, names] : kinds) {
            if (std::any_of(names.begin(), names.end(), [&](const QString &n) { return n.startsWith(folded); }))
                result.append(filter);
        }
        for (const auto &type : FileTypes::all()) {
            if (type.startsWith(folded) || (FileTypes::fromWord(folded) == type))
                result.append(SearchFilter::fileType(type));
        }
    }
    result.append(SearchFilter::text(trimmed));
    return result;
}

} // namespace SearchSuggestions

} // namespace ncp::domain
