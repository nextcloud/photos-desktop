// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Recently deleted (SPEC §7.14, Apple §7.14): the media in the account's trash bin, restore, delete for good, empty.
// The trash is not part of the index; it is read from the server when the page opens. Previews come from
// `image://trash/<fileId>/<size>` (files_trashbin's preview route).

#pragma once

#include "core/Session.h"
#include "net/Trashbin.h"
#include "SessionBound.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickAsyncImageProvider>

namespace ncp::core {
class AppModel;
}

namespace ncp::ui {

class TrashModel : public QAbstractListModel, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged)
    Q_PROPERTY(double totalSize READ totalSize NOTIFY countChanged)

public:
    enum Roles { FileIdRole = Qt::UserRole + 1, NameRole, LocationRole, DeletedAtRole, SizeRole, IsVideoRole, PreviewRole };

    explicit TrashModel(QObject *parent = nullptr);
    bool loading() const { return m_loading; }
    bool busy() const { return m_busy > 0; }
    QString error() const { return m_error; }
    double totalSize() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void reload();
    /// Restores items (by row) to where they were; the library picks them up with the next sync.
    Q_INVOKABLE void restore(const QVariantList &rows);
    Q_INVOKABLE void deletePermanently(const QVariantList &rows);
    Q_INVOKABLE void emptyTrash();
    Q_INVOKABLE double sizeOf(const QVariantList &rows) const;

Q_SIGNALS:
    void sessionChanged();
    void countChanged();
    void loadingChanged();
    void finished(const QString &message);

private:
    enum class Action { Restore, Delete, Empty };
    void run(Action action, const QVariantList &rows);
    std::vector<net::TrashItem> itemsAt(const QVariantList &rows) const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    std::vector<net::TrashItem> m_items;
    bool m_loading = false;
    int m_busy = 0;
    QString m_error;
    quint64 m_generation = 0;
};

/// `image://trash/<fileId>/<size>`: previews of trashed files, with the account's credentials.
class TrashImageProvider : public QQuickAsyncImageProvider
{
public:
    explicit TrashImageProvider(core::AppModel *app);
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    QPointer<core::AppModel> m_app;
};

} // namespace ncp::ui
