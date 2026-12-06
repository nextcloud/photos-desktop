// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// On this day, the year recap and trips (Apple ME-1…ME-3).

#pragma once

#include "core/Session.h"
#include "domain/CommandPalette.h"
#include "domain/Memories.h"
#include "SessionBound.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

/// On this day, the year recap and trips (Apple ME-1…ME-3).
class MemoryModel : public QAbstractListModel, public SessionBound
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
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    std::vector<Row> m_rows;
    int m_limit = 0;
    bool m_loaded = false;
    QTimer m_debounce;
    QTimer m_dayTimer;
    QDate m_day;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
