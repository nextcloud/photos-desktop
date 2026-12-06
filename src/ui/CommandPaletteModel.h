// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The command palette's entries for the typed words (Apple §16.2).

#pragma once

#include "core/Session.h"
#include "domain/CommandPalette.h"
#include "domain/NaturalSearch.h"
#include "SessionBound.h"
#include "store/SearchStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

/// The command palette's entries for the typed words (Apple §16.2).
class CommandPaletteModel : public QAbstractListModel, public SessionBound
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

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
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
