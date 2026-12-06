// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Share dialog of an own album (SPEC §7.6, Apple SH-1/SH-2): collaborators (users and groups found by the sharee
// search), the public link, removing people or the link. Changes go through the outbox (Session::
// setAlbumCollaborators); the list follows the album in the store, so the link's token appears once the server made
// it.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

class AlbumShareModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString albumId READ albumId WRITE setAlbumId NOTIFY albumIdChanged)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    /// Users and groups: `{id, label, type, isGroup}`.
    Q_PROPERTY(QVariantList people READ people NOTIFY changed)
    Q_PROPERTY(bool hasLink READ hasLink NOTIFY changed)
    /// Empty while the server has not made the link's token yet.
    Q_PROPERTY(QString linkUrl READ linkUrl NOTIFY changed)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY resultsChanged)
    Q_PROPERTY(QString searchError READ searchError NOTIFY resultsChanged)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)

public:
    explicit AlbumShareModel(QObject *parent = nullptr);

    QString albumId() const { return m_albumId; }
    void setAlbumId(const QString &albumId);
    QString title() const { return m_title; }
    QVariantList people() const { return m_people; }
    bool hasLink() const { return m_hasLink; }
    QString linkUrl() const { return m_linkUrl; }
    QVariantList results() const { return m_results; }
    bool searching() const { return m_searching; }
    QString searchError() const { return m_searchError; }
    bool pending() const { return m_pending; }

    /// Searches users and groups (debounced; at least 1 character).
    Q_INVOKABLE void search(const QString &text);
    Q_INVOKABLE void add(const QVariantMap &sharee);
    Q_INVOKABLE void remove(int type, const QString &id);
    Q_INVOKABLE void createLink();
    Q_INVOKABLE void removeLink();

Q_SIGNALS:
    void sessionChanged();
    void albumIdChanged();
    void changed();
    void resultsChanged();

private:
    void reload();
    void runSearch();
    void write(const QList<Collaborator> &desired);

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_albumId;
    QString m_title;
    QList<Collaborator> m_collaborators;
    QVariantList m_people;
    bool m_hasLink = false;
    QString m_linkUrl;
    bool m_pending = false;
    QTimer m_debounce;
    QString m_term;
    quint64 m_generation = 0;
    QVariantList m_results;
    bool m_searching = false;
    QString m_searchError;
};

} // namespace ncp::ui
