// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "LinkRouter.h"

#include "domain/DeepLink.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>

using namespace Qt::StringLiterals;

namespace ncp::ui {

using domain::DeepLink;
using domain::IncomingLink;

namespace {

QString kindName(DeepLink::Kind kind)
{
    switch (kind) {
    case DeepLink::Kind::Destination:
        return u"destination"_s;
    case DeepLink::Kind::Album:
        return u"album"_s;
    case DeepLink::Kind::Photo:
        return u"photo"_s;
    case DeepLink::Kind::Place:
        return u"place"_s;
    case DeepLink::Kind::Person:
        return u"person"_s;
    case DeepLink::Kind::Tag:
        return u"tag"_s;
    case DeepLink::Kind::Folder:
        return u"folder"_s;
    case DeepLink::Kind::Search:
        return u"search"_s;
    case DeepLink::Kind::Memory:
        return u"memory"_s;
    case DeepLink::Kind::Library:
        return u"library"_s;
    }
    return {};
}

QString hostOf(const QUrl &url)
{
    QString host = url.host();
    if (url.port() > 0)
        host += u':' + QString::number(url.port());
    const QString path = url.path();
    if (!path.isEmpty() && path != u"/")
        host += path;
    return host;
}

} // namespace

LinkRouter::LinkRouter(QObject *parent)
    : QObject(parent)
{
}

QVariantMap LinkRouter::resolve(const QString &text, const QVariantList &accounts, const QString &activeAccountId) const
{
    QList<Account> list;
    for (const auto &value : accounts) {
        const auto map = value.toMap();
        Account account;
        account.serverUrl = map.value(u"serverUrl"_s).toString();
        account.userId = map.value(u"userId"_s).toString();
        account.loginName = map.value(u"loginName"_s, account.userId).toString();
        account.displayName = map.value(u"displayName"_s).toString();
        list.append(account);
    }
    const auto resolved = IncomingLink::resolve(text, list, activeAccountId);
    if (!resolved)
        return {};
    QVariantMap result;
    switch (resolved->kind) {
    case IncomingLink::Kind::Open:
        result.insert(u"kind"_s, u"open"_s);
        break;
    case IncomingLink::Kind::SwitchAccount:
        result.insert(u"kind"_s, u"switch"_s);
        break;
    case IncomingLink::Kind::UnknownAccount:
        result.insert(u"kind"_s, u"unknown"_s);
        break;
    case IncomingLink::Kind::PublicAlbum:
        result.insert(u"kind"_s, u"public"_s);
        break;
    }
    result.insert(u"route"_s, QVariantMap{{u"kind"_s, kindName(resolved->link.kind)},
                                         {u"value"_s, resolved->link.value},
                                         {u"fileId"_s, resolved->link.fileId}});
    result.insert(u"accountIds"_s, resolved->accountIds);
    result.insert(u"account"_s, resolved->account);
    result.insert(u"serverUrl"_s, resolved->serverUrl.toString());
    result.insert(u"host"_s, hostOf(resolved->serverUrl));
    result.insert(u"token"_s, resolved->token);
    result.insert(u"link"_s, text.trimmed());
    return result;
}

QVariantMap LinkRouter::parsePublicLink(const QString &text) const
{
    const auto parsed = domain::PublicLink::parse(text);
    if (!parsed)
        return {{u"valid"_s, false}};
    return {{u"valid"_s, true},
            {u"serverUrl"_s, parsed->first.toString()},
            {u"host"_s, hostOf(parsed->first)},
            {u"token"_s, parsed->second},
            {u"link"_s, domain::PublicLink::url(parsed->first.toString(), parsed->second)}};
}

QString LinkRouter::publicLinkUrl(const QString &serverUrl, const QString &token) const
{
    return domain::PublicLink::url(serverUrl, token);
}

QString LinkRouter::clipboardText() const
{
    return QGuiApplication::clipboard()->text().trimmed();
}

bool LinkRouter::openServerLink(const QString &link, const QString &serverUrl) const
{
    const QUrl url(link);
    if (!domain::isServerWebLink(url, serverUrl))
        return false;
    return QDesktopServices::openUrl(url);
}

} // namespace ncp::ui
