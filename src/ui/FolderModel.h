// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The subfolders of a folder of the timeline (SPEC §7.11): a Depth-1 listing, `.nomedia` folders left out, only
// folders with media in the index. The empty path lists the timeline folders themselves.

#pragma once

#include "core/Discover.h"
#include "core/Session.h"
#include "SessionBound.h"
#include "store/DiscoverStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

/// The subfolders of a folder of the timeline (SPEC §7.11): a Depth-1 listing, `.nomedia` folders left out, only
/// folders with media in the index. The empty path lists the timeline folders themselves.
class FolderModel : public QAbstractListModel, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    /// Set when the server could not be asked (the folders then come from the index).
    Q_PROPERTY(QString error READ error NOTIFY loadingChanged)
    /// The timeline folders (the roots of the browser).
    Q_PROPERTY(QStringList roots READ roots NOTIFY sessionChanged)

public:
    enum Roles { PathRole = Qt::UserRole + 1, NameRole, ItemCountRole, CoverRole, CoverEtagRole };
    explicit FolderModel(QObject *parent = nullptr);
    QString path() const { return m_path; }
    void setPath(const QString &path);
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QStringList roots() const;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE void reload();

    struct Row
    {
        QString path;
        QString name;
        store::FolderStats stats;
    };

Q_SIGNALS:
    void sessionChanged();
    void pathChanged();
    void countChanged();
    void loadingChanged();

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_path;
    std::vector<Row> m_rows;
    bool m_loading = false;
    QString m_error;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
