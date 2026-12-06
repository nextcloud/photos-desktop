// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The service behind "Add from Phone…" (SPEC-2026-11-27 §8.9): creates `<upload folder>/From phone/<date>` and an
// upload-only public link to it (expires in an hour, download hidden), looks for arrivals every 5 seconds while the
// link is there, puts them into the index through the account's writer connection (the session's store, SPEC §4.3)
// and into the album through the outbox, and deletes the link when it is stopped, has expired or the service goes
// away. The network runs on worker threads; the service lives on the session's thread.

#pragma once

#include "Session.h"

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

namespace ncp::core {

class PhoneUploadService : public QObject
{
    Q_OBJECT
public:
    explicit PhoneUploadService(Session *session, QObject *parent = nullptr);
    /// Deletes the link when one is still there (waits up to 3 seconds for the server).
    ~PhoneUploadService() override;

    /// The link stays usable this long; `stop` deletes it earlier.
    static constexpr int lifetimeMs = 60 * 60 * 1000;

    /// The album the arrivals go into (empty: the Library only).
    void setAlbumId(const QString &albumId) { m_albumId = albumId; }
    bool creating() const { return m_creating; }
    bool hasLink() const { return !m_shareId.isEmpty(); }
    QString shareId() const { return m_shareId; }
    QString url() const { return m_url; }
    QString token() const { return m_token; }
    QString folder() const { return m_folder; }
    int arrivals() const { return int(m_added.size()); }

    /// Creates the folder and the link (`label` is the link's name on the server); `ready` or `failed` follows.
    void start(const QString &label);
    /// Deletes the link (the folder and what arrived stay).
    void stop();
    /// Looks for arrivals now (the timer does it every 5 seconds while the link is there).
    void poll();
    /// Watches `folder` as if a link to it had been created (tests: the mock server has no sharing API).
    void watch(const QString &folder, const QSet<qint64> &known = {});

Q_SIGNALS:
    void ready();
    /// The link could not be created; `error` may be empty.
    void failed(const QString &error);
    /// The hour is over: the link was deleted.
    void expired();
    /// New files arrived: how many since the start, and the name of the latest.
    void arrived(int total, const QString &lastName);

private:
    QPointer<Session> m_session;
    QString m_albumId;
    QString m_shareId;
    QString m_url;
    QString m_token;
    QString m_folder;
    QSet<qint64> m_known;
    QSet<qint64> m_added;
    QTimer m_poll;
    bool m_creating = false;
    bool m_watching = false;
    bool m_polling = false;
    quint64 m_generation = 0;
};

} // namespace ncp::core
