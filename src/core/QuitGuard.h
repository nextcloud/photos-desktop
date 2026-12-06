// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What a quit would interrupt: every service with work that takes long (manual uploads, the backup, an import from a
// device, a library import) says so here with a sentence for the user, and "Quit" asks first while there is one
// (`Uploads::requestQuit`, the question in the main window). The services do not know each other; this list is where
// they meet. GUI thread only.

#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

namespace ncp::core::QuitGuard {

/// A sentence for the user while the work runs ("A backup is still running. It continues …"), empty otherwise.
using Reason = std::function<QString()>;

/// Asked on every quit until `owner` is destroyed.
void add(QObject *owner, Reason reason);
/// What is running now, in the order the services were added.
QStringList reasons();
/// The reasons as one text for the question; empty when nothing would be interrupted.
QString question();

} // namespace ncp::core::QuitGuard
