// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// QML models of Discover (SPEC §7.7, §7.12, Apple §16.2): memories, search with suggestions and chips, smart albums
// kept on this device, and the command palette. Queries and computations run off the GUI thread and follow the account
// database's changes, like the models in Models.h.

#pragma once

#include "core/Session.h"
#include "domain/NaturalSearch.h"
#include "SessionBound.h"
#include "store/SearchStore.h"
#include "VocabularyLoader.h"

#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

/// The search screen's state: typed text, chips, suggestions, what the words were understood as (Apple SR-1, SR-2,
/// §16.2), and saving the chips as a smart album (SR-5).
class SearchModel : public QObject, public SessionBound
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

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
    VocabularyLoader m_vocabulary;
    QString m_text;
    QList<domain::SearchFilter> m_chips;
    QList<domain::SearchFilter> m_suggestions;
    domain::NaturalSearch::Interpretation m_understood;
};

} // namespace ncp::ui
