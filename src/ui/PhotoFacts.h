// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the viewer's info panel shows of one photo beyond its row in the index (Apple §7.4): the camera, lens and
// exposure (Insights' EXIF, read from the server when missing), its albums, the people found in it and its tags.
// Follows the store, so a tag added or an album changed shows at once; `mediaRevision` tells the viewer to read the
// item again after its date or place was changed.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

class PhotoFacts : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// 0 reads nothing (the panel is closed).
    Q_PROPERTY(qint64 fileId READ fileId WRITE setFileId NOTIFY fileIdChanged)
    /// "Nikon D700", "iPhone 14 Pro" (empty when unknown).
    Q_PROPERTY(QString camera READ camera NOTIFY changed)
    Q_PROPERTY(QString lens READ lens NOTIFY changed)
    /// "35 mm ƒ/2.8 1/250 s ISO 400" (empty while unknown).
    Q_PROPERTY(QString exposure READ exposure NOTIFY changed)
    /// `{albumId, title}`, by title.
    Q_PROPERTY(QVariantList albums READ albums NOTIFY changed)
    /// `{name, isNamed}`, named people first.
    Q_PROPERTY(QVariantList people READ people NOTIFY changed)
    /// `{tagId, name, color}`, without the culling tags (rating and flag).
    Q_PROPERTY(QVariantList tags READ tags NOTIFY changed)
    /// Bumped when the index's media rows changed (bind to it to read `Session.item()` again).
    Q_PROPERTY(int mediaRevision READ mediaRevision NOTIFY mediaRevisionChanged)

public:
    explicit PhotoFacts(QObject *parent = nullptr);
    qint64 fileId() const { return m_fileId; }
    void setFileId(qint64 fileId);
    QString camera() const { return m_camera; }
    QString lens() const { return m_lens; }
    QString exposure() const { return m_exposure; }
    QVariantList albums() const { return m_albums; }
    QVariantList people() const { return m_people; }
    QVariantList tags() const { return m_tags; }
    int mediaRevision() const { return m_mediaRevision; }

Q_SIGNALS:
    void sessionChanged();
    void fileIdChanged();
    void changed();
    void mediaRevisionChanged();

private:
    void reload();

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
    qint64 m_fileId = 0;
    QString m_camera, m_lens, m_exposure;
    QVariantList m_albums, m_people, m_tags;
    int m_mediaRevision = 0;
    bool m_mediaDirty = false;
    QTimer m_coalesce;
    QMetaObject::Connection m_facts;
};

} // namespace ncp::ui
