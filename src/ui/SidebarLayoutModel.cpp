// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SidebarLayoutModel.h"

#include <QJsonDocument>
#include <QSettings>

using namespace Qt::StringLiterals;

namespace ncp::ui {

SidebarLayoutModel::SidebarLayoutModel(QObject *parent)
    : QObject(parent)
{
}

void SidebarLayoutModel::setAccountId(const QString &accountId)
{
    if (m_accountId == accountId)
        return;
    m_accountId = accountId;
    load();
}

QString SidebarLayoutModel::key() const
{
    // Account ids may hold slashes and colons (server URLs); QSettings keys must not.
    return u"sidebar/"_s + QString::fromLatin1(m_accountId.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

void SidebarLayoutModel::load()
{
    if (m_accountId.isEmpty()) {
        m_layout = domain::SidebarLayout::defaults();
    } else {
        const QByteArray stored = QSettings().value(key()).toByteArray();
        m_layout = domain::SidebarLayout::fromJson(QJsonDocument::fromJson(stored).object());
    }
    ++m_revision;
    Q_EMIT changed();
}

void SidebarLayoutModel::save()
{
    if (!m_accountId.isEmpty()) {
        QSettings settings;
        if (m_layout.isDefault())
            settings.remove(key());
        else
            settings.setValue(key(), QJsonDocument(m_layout.toJson()).toJson(QJsonDocument::Compact));
    }
    ++m_revision;
    Q_EMIT changed();
}

QStringList SidebarLayoutModel::pinnedRows() const
{
    QStringList rows;
    for (const QString &row : m_layout.pinned)
        if (!m_layout.isHidden(row))
            rows.append(row);
    return rows;
}

QStringList SidebarLayoutModel::utilityRows() const
{
    QStringList rows;
    for (const QString &row : m_layout.utilities)
        if (!m_layout.isHidden(row))
            rows.append(row);
    return rows;
}

bool SidebarLayoutModel::canMove(const QString &row, int delta) const
{
    auto copy = m_layout;
    return copy.move(row, delta);
}

void SidebarLayoutModel::pin(const QString &row)
{
    if (m_layout.pin(row))
        save();
}

void SidebarLayoutModel::unpin(const QString &row)
{
    if (m_layout.unpin(row))
        save();
}

void SidebarLayoutModel::move(const QString &row, int delta)
{
    if (m_layout.move(row, delta))
        save();
}

void SidebarLayoutModel::moveBefore(const QString &row, const QString &before)
{
    if (m_layout.moveBefore(row, before))
        save();
}

bool SidebarLayoutModel::canDrop(const QString &row, const QStringList &visibleRows, int slot) const
{
    return m_layout.dropBefore(row, visibleRows, slot).has_value();
}

bool SidebarLayoutModel::drop(const QString &row, const QStringList &visibleRows, int slot)
{
    if (!m_layout.drop(row, visibleRows, slot))
        return false;
    save();
    return true;
}

int SidebarLayoutModel::slotAt(const QVariantList &rowCentres, qreal y) const
{
    QList<double> centres;
    centres.reserve(rowCentres.size());
    for (const auto &centre : rowCentres)
        centres.append(centre.toDouble());
    return domain::SidebarLayout::slotAt(centres, y);
}

void SidebarLayoutModel::setHidden(const QString &row, bool hide)
{
    if (m_layout.setHidden(row, hide))
        save();
}

void SidebarLayoutModel::pinAlbum(const QString &albumId)
{
    m_layout.pinAlbum(albumId);
    save();
}

void SidebarLayoutModel::unpinAlbum(const QString &albumId)
{
    m_layout.unpinAlbum(albumId);
    save();
}

void SidebarLayoutModel::restoreDefaults()
{
    const QStringList albums = m_layout.pinnedAlbums; // pinned albums are not part of "the sidebar's rows"
    m_layout = domain::SidebarLayout::defaults();
    m_layout.pinnedAlbums = albums;
    save();
}

QString SidebarLayoutModel::toJson() const
{
    return QString::fromUtf8(QJsonDocument(m_layout.toJson()).toJson(QJsonDocument::Compact));
}

} // namespace ncp::ui
