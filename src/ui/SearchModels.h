// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// QML models of Discover (SPEC §7.7, §7.12, Apple §16.2): memories, search with suggestions and chips, smart albums
// kept on this device, and the command palette. Queries and computations run off the GUI thread and follow the account
// database's changes, like the models in Models.h.

#pragma once

#include "core/Session.h"
#include "domain/CommandPalette.h"
#include "domain/Memories.h"
#include "domain/NaturalSearch.h"
#include "store/SearchStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

/// The vocabulary of an account (places, people, tags, albums), loaded off the GUI thread and kept current.
class VocabularyLoader : public QObject
{
    Q_OBJECT
public:
    explicit VocabularyLoader(QObject *parent = nullptr);
    void setSession(core::Session *session);
    const domain::SearchVocabulary &vocabulary() const { return m_vocabulary; }
    void reload();

Q_SIGNALS:
    void loaded();

private:
    QPointer<core::Session> m_session;
    domain::SearchVocabulary m_vocabulary;
    QTimer m_debounce;
    quint64 m_generation = 0;
};

/// On this day, the year recap and trips (Apple ME-1…ME-3).
class MemoryModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY limitChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY countChanged)

public:
    enum Roles {
        MemoryIdRole = Qt::UserRole + 1,
        TitleRole,
        SubtitleRole,
        KindRole,
        CoverRole,
        CoverEtagRole,
        ItemCountRole,
        FileIdsRole,
    };

    explicit MemoryModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    int limit() const { return m_limit; }
    void setLimit(int limit);
    bool loaded() const { return m_loaded; }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE QVariantMap memory(const QString &memoryId) const;
    /// How many memories of a kind ("onthisday", "trip", "recap") there are.
    Q_INVOKABLE int countOf(const QString &kind) const;
    /// The name of an album to save a memory as (unique among the account's albums).
    Q_INVOKABLE QString albumName(const QString &memoryId) const;
    Q_INVOKABLE void reload();

Q_SIGNALS:
    void sessionChanged();
    void limitChanged();
    void countChanged();

private:
    struct Row
    {
        domain::Memory memory;
        QString subtitle;
        QString coverEtag;
    };
    QVariantMap toMap(const Row &row) const;
    QPointer<core::Session> m_session;
    std::vector<Row> m_rows;
    int m_limit = 0;
    bool m_loaded = false;
    QTimer m_debounce;
    QTimer m_dayTimer;
    QDate m_day;
    quint64 m_generation = 0;
};

/// The search screen's state: typed text, chips, suggestions, what the words were understood as (Apple SR-1, SR-2,
/// §16.2), and saving the chips as a smart album (SR-5).
class SearchModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY textChanged)
    Q_PROPERTY(QVariantList chips READ chips NOTIFY chipsChanged)
    Q_PROPERTY(QVariantList suggestions READ suggestions NOTIFY suggestionsChanged)
    Q_PROPERTY(QVariantList understood READ understood NOTIFY suggestionsChanged)
    /// The JSON the grid's `MediaModel { source: "query" }` takes: the chips and the typed text.
    Q_PROPERTY(QString queryKey READ queryKey NOTIFY queryChanged)
    Q_PROPERTY(bool hasQuery READ hasQuery NOTIFY queryChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY queryChanged)

public:
    explicit SearchModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QString text() const { return m_text; }
    void setText(const QString &text);
    QVariantList chips() const;
    QVariantList suggestions() const;
    QVariantList understood() const;
    QString queryKey() const;
    bool hasQuery() const { return !m_chips.isEmpty() || !m_text.trimmed().isEmpty(); }
    QString summary() const;

    /// Adds the suggestion as a chip; the typed text is used up.
    Q_INVOKABLE void addSuggestion(int index);
    /// Applies what the words were understood as (replacing a date or media-kind chip already there).
    Q_INVOKABLE bool applyUnderstood();
    Q_INVOKABLE void removeChip(int index);
    Q_INVOKABLE void clear();
    /// Replaces the chips (from the command palette or a smart album).
    Q_INVOKABLE void setFiltersJson(const QString &json);
    /// A name for a smart album of the chips ("Lisbon · 2019").
    Q_INVOKABLE QString suggestedName() const;
    /// Saves the chips (and the words) as a smart album on this device; returns its id.
    Q_INVOKABLE QString saveSmartAlbum(const QString &name);

    QList<domain::SearchFilter> filters() const;

Q_SIGNALS:
    void sessionChanged();
    void textChanged();
    void chipsChanged();
    void suggestionsChanged();
    void queryChanged();
    /// The typed text became a chip; the field should be emptied.
    void textConsumed();

private:
    void update();
    void addChip(const domain::SearchFilter &filter);
    domain::SearchDates::Context context() const;

    QPointer<core::Session> m_session;
    VocabularyLoader m_vocabulary;
    QString m_text;
    QList<domain::SearchFilter> m_chips;
    QList<domain::SearchFilter> m_suggestions;
    domain::NaturalSearch::Interpretation m_understood;
};

/// Smart albums kept on this device.
class SmartAlbumModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { SmartAlbumIdRole = Qt::UserRole + 1, NameRole, SummaryRole, FiltersJsonRole };
    explicit SmartAlbumModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QVariantMap get(const QString &id) const;
    Q_INVOKABLE void rename(const QString &id, const QString &name);
    Q_INVOKABLE void remove(const QString &id);

Q_SIGNALS:
    void sessionChanged();
    void countChanged();

private:
    void reload();
    QPointer<core::Session> m_session;
    std::vector<store::Discover::SmartAlbum> m_rows;
    QTimer m_debounce;
};

/// The command palette's entries for the typed words (Apple §16.2).
class CommandPaletteModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(bool hasSelection READ hasSelection WRITE setHasSelection NOTIFY queryChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { ItemIdRole = Qt::UserRole + 1, TitleRole, SubtitleRole, IconRole, KindRole, KindLabelRole };
    explicit CommandPaletteModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    bool hasSelection() const { return m_hasSelection; }
    void setHasSelection(bool value);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// The app's commands and destinations, from QML: [{id, title, icon, keywords, kind: "command"|"destination"|
    /// "settings", needsSelection}].
    Q_INVOKABLE void setCommands(const QVariantList &commands);
    /// Reads albums, places, people, tags, smart albums and years again (when the palette opens).
    Q_INVOKABLE void refresh();
    /// Remembers the entry as recent and returns what it does ({type, …}).
    Q_INVOKABLE QVariantMap activate(int row);

Q_SIGNALS:
    void sessionChanged();
    void queryChanged();
    void countChanged();

private:
    void rerank();
    QString recentsPath() const;
    void loadRecents();

    QPointer<core::Session> m_session;
    QString m_query;
    bool m_hasSelection = false;
    QList<domain::CommandPalette::Item> m_commands;
    QList<domain::CommandPalette::Item> m_library;
    QList<domain::CommandPalette::Item> m_rows;
    domain::SearchVocabulary m_vocabulary;
    QStringList m_recents;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
