// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The operating system's own way to confirm the user, for the app lock and the Archive (SPEC §10, §3.3): Windows Hello
// (`UserConsentVerifier`), LocalAuthentication on the Mac (Touch ID or the login password). Linux has none the app
// can use; there (and wherever the system has nothing set up) the app PIN is used instead. Also: noticing that the
// screen was locked, where the system tells.

#pragma once

#include <QObject>
#include <QString>

#include <functional>

namespace ncp::platform {

/// Asks whether the system can confirm the user now; `done(available)` runs on `context`'s thread.
void checkSystemAuthentication(QObject *context, std::function<void(bool available)> done);
/// "Touch ID or your password", "Windows Hello" — for buttons and explanations.
QString systemAuthenticationName();
/// Shows the system's prompt with `reason`; `done(granted, message)` runs on `context`'s thread.
void authenticate(const QString &reason, QObject *context, std::function<void(bool granted, const QString &message)> done);
/// Calls `onLocked` (on `context`'s thread) whenever the screen gets locked. Returns false where that cannot be noticed.
/// Linux: logind/the screen saver over D-Bus; Windows: WTSRegisterSessionNotification (call on the GUI thread).
bool watchScreenLock(QObject *context, std::function<void()> onLocked);

} // namespace ncp::platform
