// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The editable sidebar for QML (SPEC §6.2, Apple §19.1): the rows of the first group and of Utilities in their order,
// hidden rows, pinned albums; Pin/Unpin, Hide, Move Up/Down, Restore Default Sidebar. Persisted per account in the
// settings (`sidebar/<account>`); the default layout stores nothing.

#pragma once

#include "domain/SidebarLayout.h"

#include <QObject>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

class SidebarLayoutModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    /// The account the layout belongs to (empty: no account, the default layout).
    Q_PROPERTY(QString accountId READ accountId WRITE setAccountId NOTIFY changed)
    /// Visible rows of the first group and of Utilities, in order.
    Q_PROPERTY(QStringList pinnedRows READ pinnedRows NOTIFY changed)
    Q_PROPERTY(QStringList utilityRows READ utilityRows NOTIFY changed)
    /// Every first-group / Utilities row, hidden ones too (the Edit Sidebar dialog).
    Q_PROPERTY(QStringList allPinned READ allPinned NOTIFY changed)
    Q_PROPERTY(QStringList allUtilities READ allUtilities NOTIFY changed)
    Q_PROPERTY(QStringList albumGroupRows READ albumGroupRows CONSTANT)
    Q_PROPERTY(QStringList pinnedAlbums READ pinnedAlbums NOTIFY changed)
    Q_PROPERTY(bool isDefault READ isDefault NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit SidebarLayoutModel(QObject *parent = nullptr);

    QString accountId() const { return m_accountId; }
    void setAccountId(const QString &accountId);
    QStringList pinnedRows() const;
    QStringList utilityRows() const;
    QStringList allPinned() const { return m_layout.pinned; }
    QStringList allUtilities() const { return m_layout.utilities; }
    QStringList albumGroupRows() const { return domain::SidebarLayout::albumGroupRows(); }
    QStringList pinnedAlbums() const { return m_layout.pinnedAlbums; }
    bool isDefault() const { return m_layout.isDefault(); }
    int revision() const { return m_revision; }

    Q_INVOKABLE bool isPinned(const QString &row) const { return m_layout.isPinned(row); }
    Q_INVOKABLE bool isHidden(const QString &row) const { return m_layout.isHidden(row); }
    Q_INVOKABLE bool canHide(const QString &row) const { return domain::SidebarLayout::canHide(row); }
    Q_INVOKABLE bool canUnpin(const QString &row) const { return domain::SidebarLayout::canUnpin(row); }
    /// Whether the row can go up (-1) or down (+1) in its group.
    Q_INVOKABLE bool canMove(const QString &row, int delta) const;
    Q_INVOKABLE bool isAlbumPinned(const QString &albumId) const { return m_layout.pinnedAlbums.contains(albumId); }

    Q_INVOKABLE void pin(const QString &row);
    Q_INVOKABLE void unpin(const QString &row);
    Q_INVOKABLE void move(const QString &row, int delta);
    Q_INVOKABLE void moveBefore(const QString &row, const QString &before);
    Q_INVOKABLE void setHidden(const QString &row, bool hide);
    // memory-perf: drag to reorder (Apple §19.1), see SidebarLayout::dropBefore.
    Q_INVOKABLE bool canDrop(const QString &row, const QStringList &visibleRows, int slot) const;
    Q_INVOKABLE bool drop(const QString &row, const QStringList &visibleRows, int slot);
    Q_INVOKABLE int slotAt(const QVariantList &rowCentres, qreal y) const;
    Q_INVOKABLE void pinAlbum(const QString &albumId);
    Q_INVOKABLE void unpinAlbum(const QString &albumId);
    Q_INVOKABLE void restoreDefaults();
    /// The layout as JSON (automation).
    Q_INVOKABLE QString toJson() const;

Q_SIGNALS:
    void changed();

private:
    void load();
    void save();
    QString key() const;

    QString m_accountId;
    domain::SidebarLayout m_layout = domain::SidebarLayout::defaults();
    int m_revision = 0;
};

} // namespace ncp::ui
