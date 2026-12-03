// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Deep links for QML (SPEC §4.8): `Links.resolve(text, App.accounts, activeId)` says what a `nextcloudphotos://`
// link, a web link of an account's server or a public album link opens (domain::IncomingLink), as a map.

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

class LinkRouter : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Links)
    QML_SINGLETON

public:
    explicit LinkRouter(QObject *parent = nullptr);

    /// `{kind: "open"|"switch"|"unknown"|"public", route: {kind, value, fileId}, accountIds, account, serverUrl, host,
    /// token, link}`; an empty map for text that is not a link the app opens.
    Q_INVOKABLE QVariantMap resolve(const QString &text, const QVariantList &accounts, const QString &activeAccountId) const;
    /// `{valid, serverUrl, host, token, link}` of a public album link.
    Q_INVOKABLE QVariantMap parsePublicLink(const QString &text) const;
    /// The web app's link of a public album.
    Q_INVOKABLE QString publicLinkUrl(const QString &serverUrl, const QString &token) const;
    /// Opens a link the server handed out in the browser, only when it is http(s) on the account's server
    /// (domain::isServerWebLink). False when refused or the browser couldn't be started.
    Q_INVOKABLE bool openServerLink(const QString &link, const QString &serverUrl) const;
    /// The clipboard's text (QML can't read it), for pasted links.
    Q_INVOKABLE QString clipboardText() const;
};

} // namespace ncp::ui
