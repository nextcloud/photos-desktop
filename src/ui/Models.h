// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// List models for QML that observe the account database (SPEC §4.3.3): every query runs off the GUI thread, re-runs
// (debounced) when a commit touched one of its tables, and replaces the model's rows.

#pragma once

#include "core/Session.h"
#include "store/AccountStore.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

#include <memory>

namespace ncp::ui {

/// The items of a grid: the timeline, an album, a place, a folder, the archive, search results.
class MediaModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY filterChanged)
    Q_PROPERTY(QString key READ key WRITE setKey NOTIFY filterChanged)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY filterChanged)
    Q_PROPERTY(bool favoritesOnly READ favoritesOnly WRITE setFavoritesOnly NOTIFY filterChanged)
    // photographer: ratings and flags filter (`domain::CullFilter::fromString`), and source "ids" in the key's order
    // ("Show Similar": most alike first).
    Q_PROPERTY(QString cullFilter READ cullFilter WRITE setCullFilter NOTIFY filterChanged)
    Q_PROPERTY(bool keepOrder READ keepOrder WRITE setKeepOrder NOTIFY filterChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY countChanged)
    Q_PROPERTY(int photoCount READ photoCount NOTIFY countChanged)
    Q_PROPERTY(int videoCount READ videoCount NOTIFY countChanged)

public:
    enum Roles { FileIdRole = Qt::UserRole + 1, EtagRole, IsVideoRole, IsFavoriteRole, DurationRole, TimestampRole };

    explicit MediaModel(QObject *parent = nullptr);

    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QString source() const { return m_source; }
    void setSource(const QString &source);
    QString key() const { return m_key; }
    void setKey(const QString &key);
    QString kind() const { return m_kind; }
    void setKind(const QString &kind);
    bool favoritesOnly() const { return m_favoritesOnly; }
    void setFavoritesOnly(bool value);
    QString cullFilter() const { return m_cullFilter; } // photographer
    void setCullFilter(const QString &filter);
    bool keepOrder() const { return m_keepOrder; }
    void setKeepOrder(bool value);
    int count() const { return int(m_items ? m_items->size() : 0); }
    bool loaded() const { return m_loaded; }
    int photoCount() const;
    int videoCount() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE qint64 fileIdAt(int index) const;
    Q_INVOKABLE int indexOf(qint64 fileId) const;
    Q_INVOKABLE QVariantList fileIds(const QVariantList &indices) const;
    Q_INVOKABLE QVariantMap get(int index) const;
    /// The image provider URL for an item at a bucket size.
    Q_INVOKABLE QString previewSource(int index, int bucket) const;

    using Items = std::vector<store::GridItem>;
    std::shared_ptr<const Items> items() const { return m_items; }
    store::MediaFilter filter() const;

Q_SIGNALS:
    void sessionChanged();
    void filterChanged();
    void countChanged();
    /// Rows were replaced (the grid relays out, keeping its anchor).
    void itemsReplaced();

private:
    void schedule(int delayMs = 0);
    void reload();

    QPointer<core::Session> m_session;
    QString m_source = QStringLiteral("timeline");
    QString m_key;
    QString m_kind = QStringLiteral("all");
    bool m_favoritesOnly = false;
    QString m_cullFilter; // photographer
    bool m_keepOrder = false;
    std::shared_ptr<const Items> m_items;
    QHash<FileId, int> m_indexByFile;
    QTimer m_debounce;
    quint64 m_generation = 0;
    bool m_loaded = false;
    bool m_queryRunning = false;
    bool m_queryAgain = false;
};

/// Albums (own, shared, or all) of the session's account.
class AlbumModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY kindChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY kindChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        ItemCountRole,
        CoverRole,
        CoverEtagRole,
        IsSharedRole,
        OwnerRole,
        LocationRole,
        DateTextRole
    };
    explicit AlbumModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QString kind() const { return m_kind; }
    void setKind(const QString &kind);
    int limit() const { return m_limit; }
    void setLimit(int limit);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE QVariantMap get(int row) const;

Q_SIGNALS:
    void sessionChanged();
    void kindChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        Album album;
        QString coverEtag;
    };
    QPointer<core::Session> m_session;
    QString m_kind = QStringLiteral("all");
    int m_limit = 0;
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

/// Places of the session's account (server places).
class PlaceModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles { NameRole = Qt::UserRole + 1, CountryRole, ItemCountRole, CoverRole, CoverEtagRole };
    explicit PlaceModel(QObject *parent = nullptr);
    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

Q_SIGNALS:
    void sessionChanged();
    void countChanged();

private:
    void reload();
    struct Row
    {
        Place place;
        QString coverEtag;
    };
    QPointer<core::Session> m_session;
    std::vector<Row> m_rows;
    QTimer m_debounce;
};

/// Builds `image://photos/...` URLs (shared by models and the viewer).
QString previewUrl(FileId fileId, const QString &etag, int bucket, const QString &mimeType = {},
                   const QString &collectionPath = {}, bool hasPreview = true, const QString &edit = {});

} // namespace ncp::ui
