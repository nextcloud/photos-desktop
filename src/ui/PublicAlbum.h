// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A public album opened by its link, without an account (SPEC §7.6, Apple SH-6): read anonymously from
// `/remote.php/dav/photospublic/<token>`, previews through `publicPreview` (`image://public/<key>/<fileId>/<bucket>`),
// originals downloaded for videos and export.

#pragma once

#include "media/ImagePipeline.h"
#include "net/Sharing.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickAsyncImageProvider>

namespace ncp::ui {

class PublicAlbumModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString link READ link WRITE setLink NOTIFY linkChanged)
    Q_PROPERTY(bool valid READ valid NOTIFY linkChanged)
    Q_PROPERTY(QString host READ host NOTIFY linkChanged)
    Q_PROPERTY(QString serverUrl READ serverUrl NOTIFY linkChanged)
    Q_PROPERTY(int state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString title READ title NOTIFY stateChanged)
    Q_PROPERTY(QString description READ description NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(int count READ count NOTIFY stateChanged)

public:
    enum State { Idle, Loading, Ready, Failed };
    Q_ENUM(State)
    enum Roles { FileIdRole = Qt::UserRole + 1, NameRole, IsVideoRole, EtagRole, TimestampRole };

    explicit PublicAlbumModel(QObject *parent = nullptr);
    ~PublicAlbumModel() override;

    QString link() const { return m_link; }
    void setLink(const QString &link);
    bool valid() const { return !m_token.isEmpty(); }
    QString host() const;
    QString serverUrl() const { return m_serverUrl.toString(); }
    int state() const { return m_state; }
    QString title() const { return m_album.title; }
    QString description() const { return m_album.description; }
    QString error() const { return m_error; }
    int count() const { return int(m_children.size()); }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void load();
    Q_INVOKABLE QVariantMap get(int index) const;
    Q_INVOKABLE QString previewSource(int index, int bucket) const;
    /// Downloads the original of an item into the cache (signals `originalReady` / `originalFailed`).
    Q_INVOKABLE void fetchOriginal(int index);
    /// Saves originals (all when `indices` is empty) into a folder.
    Q_INVOKABLE void exportItems(const QVariantList &indices, const QString &folder);

    /// The pipeline of a public album opened in this process (for the image provider).
    static media::ImagePipeline *pipeline(const QString &key);

Q_SIGNALS:
    void linkChanged();
    void stateChanged();
    void originalReady(int index, const QString &path);
    void originalFailed(int index, const QString &message);
    void exportFinished(int count, const QString &folder, const QString &error);

private:
    QString key() const;
    QString cacheDirectory() const;
    void setState(State state, const QString &error = {});

    QString m_link;
    QUrl m_serverUrl;
    QString m_token;
    int m_state = Idle;
    QString m_error;
    Album m_album;
    std::vector<net::MediaParser::CollectionChild> m_children;
    media::ImagePipeline *m_pipeline = nullptr;
    quint64 m_generation = 0;
};

/// `image://public/<key>/<fileId>/<bucket>?etag=…&token=…`
class PublicPreviewProvider : public QQuickAsyncImageProvider
{
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};

} // namespace ncp::ui
