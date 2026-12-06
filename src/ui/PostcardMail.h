// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hands a postcard to the user's mail app (Apple §16.7.1). Linux: the XDG desktop portal's Email interface
// (`org.freedesktop.portal.Email.ComposeEmail`) with both sides attached as file descriptors, so it works in Flatpak
// and with any mail app the desktop knows. Windows and the Mac: `mailto:` cannot carry attachments, so the mail app
// opens with subject and text (and the link when there is one), the pictures are saved next to each other and the
// folder is shown; the caller says so.

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

namespace ncp::ui {

namespace PostcardMail {
enum class Result {
    /// The portal took the mail with its attachments.
    Composed,
    /// The mail app was opened without attachments (the caller shows the saved pictures).
    OpenedWithoutAttachments,
    Failed
};
/// Whether this desktop can attach files to a new mail (the Linux portal).
/// False until the portal has answered whenKnown()'s question.
bool canAttach();
/// Asks the portal once, without waiting; `changed` is called when it turns out to be there (`context` ends the wait).
void whenKnown(QObject *context, std::function<void()> changed);
/// `portalFailed` is called later when the Linux portal took the mail but found no mail app to give it to (`context`
/// ends the wait).
Result compose(const QString &subject, const QString &body, const QStringList &attachments, QObject *context = nullptr,
               std::function<void()> portalFailed = {});
/// The `mailto:` URL of a mail without recipient (exposed for tests).
QString mailtoUrl(const QString &subject, const QString &body);
} // namespace PostcardMail

} // namespace ncp::ui
