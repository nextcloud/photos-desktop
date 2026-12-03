// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Guest Mode (SPEC-2026-11-27 §7.1 row §16.8; Apple §16.8.3, adapted): View › Guest Mode shows only the chosen albums
// in a full-screen window of their own — no sharing, deleting, info, favourites, editing, other albums, search,
// settings or account switching; the main window, Settings and the tray's account items are hidden; links from outside
// open nothing. Leaving needs the owner: the system's authentication (Windows Hello, Touch ID / password) or the app
// PIN of the app lock; with neither set up it ends at once (the start sheet warns). It is remembered: the app comes
// back in Guest Mode after a restart.

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QStringList>

namespace ncp::ui {

class GuestModeController : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(GuestMode)
    QML_SINGLETON
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(QStringList albumIds READ albumIds NOTIFY activeChanged)
    Q_PROPERTY(QStringList albumTitles READ albumTitles NOTIFY activeChanged)
    Q_PROPERTY(QString accountId READ accountId NOTIFY activeChanged)
    /// Something can protect the mode (system authentication or an app PIN).
    Q_PROPERTY(bool protectedExit READ protectedExit NOTIFY protectionChanged)
    Q_PROPERTY(bool ending READ ending NOTIFY endingChanged)
    Q_PROPERTY(QString message READ message NOTIFY endingChanged)

public:
    static GuestModeController *instance();
    static GuestModeController *create(QQmlEngine *, QJSEngine *);

    bool active() const { return m_active; }
    QStringList albumIds() const { return m_albumIds; }
    QStringList albumTitles() const { return m_albumTitles; }
    QString accountId() const { return m_accountId; }
    bool protectedExit() const;
    bool ending() const { return m_ending; }
    QString message() const { return m_message; }

    /// Starts Guest Mode with these albums of the account shown.
    Q_INVOKABLE void start(const QStringList &albumIds, const QStringList &titles, const QString &accountId);
    /// Asks the owner to confirm: the system's prompt, else `pinRequired`, else it ends at once.
    Q_INVOKABLE void requestEnd();
    Q_INVOKABLE void endWithPin(const QString &pin);

Q_SIGNALS:
    void activeChanged();
    void protectionChanged();
    void endingChanged();
    void pinRequired();

private:
    explicit GuestModeController(QObject *parent = nullptr);
    void finish();
    void setEnding(bool ending, const QString &message = {});
    void save();

    bool m_active = false;
    QStringList m_albumIds;
    QStringList m_albumTitles;
    QString m_accountId;
    bool m_ending = false;
    QString m_message;
};

} // namespace ncp::ui
