// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What every view model with a `session` property shares: the pointer to the account's services, its getter and the
// setter that does nothing for the same session and otherwise switches in a fixed order. The view model keeps the
// property and its signal (moc needs them in the class):
//
//     class TrashModel : public QAbstractListModel, public SessionBound
//     {
//         Q_OBJECT
//         Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
//         …
//     Q_SIGNALS:
//         void sessionChanged();
//     private:
//         void emitSessionChanged() override { Q_EMIT sessionChanged(); }
//         void sessionBound() override; // e.g. reload()
//     };

#pragma once

#include "core/Session.h"

#include <QPointer>

namespace ncp::ui {

class SessionBound
{
public:
    core::Session *session() const { return m_session; }
    /// Switches to another account's session (or none): `sessionAboutToChange()`, the new pointer,
    /// `sessionAssigned()`, the `sessionChanged()` signal, `sessionBound()`. Nothing when it is the same session.
    void setSession(core::Session *session);

protected:
    SessionBound() = default;
    ~SessionBound() = default;
    SessionBound(const SessionBound &) = delete;
    SessionBound &operator=(const SessionBound &) = delete;

    /// Before the switch: `session()` is still the previous one (disconnect from it, stop what runs for it).
    virtual void sessionAboutToChange() {}
    /// The new session is set and `sessionChanged()` not yet emitted: drop the previous account's state, connect.
    virtual void sessionAssigned() {}
    /// After `sessionChanged()`: load for the new account.
    virtual void sessionBound() {}
    /// Emits the view model's `sessionChanged()` signal.
    virtual void emitSessionChanged() = 0;

    QPointer<core::Session> m_session;
};

} // namespace ncp::ui
