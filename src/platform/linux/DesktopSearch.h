// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Desktop search on Linux (SPEC-2026-11-27 §8.6): a KRunner D-Bus runner (`org.kde.krunner1`, object `/runner`) and a
// GNOME Shell search provider (`org.gnome.Shell.SearchProvider2`, object `/com/nextcloud/photos/SearchProvider`), both
// on the bus name `com.nextcloud.photos.SearchProvider` (registered in shell/). They answer with what the provider
// function finds (albums, places, smart albums, "Search photos for …"); it answers nothing while the app is locked.
// Compile-checked only on the development Mac; unverified on KDE Plasma and GNOME.

#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusArgument>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <functional>
#include <optional>

namespace ncp::platform {

struct DesktopSearchEntry
{
    QString id;
    QString title;
    QString subtitle;
    QString icon;
    /// 0…1.
    double relevance = 0.5;
};

/// One match of the KRunner protocol: (id, text, icon, type, relevance, properties).
struct KRunnerMatch
{
    QString id;
    QString text;
    QString iconName;
    int type = 30;
    double relevance = 0;
    QVariantMap properties;
};
using KRunnerMatches = QList<KRunnerMatch>;

struct KRunnerAction
{
    QString id;
    QString text;
    QString iconName;
};
using KRunnerActions = QList<KRunnerAction>;

class DesktopSearch : public QObject
{
    Q_OBJECT
public:
    using Provider = std::function<QList<DesktopSearchEntry>(const QString &query)>;

    explicit DesktopSearch(Provider provider, QObject *parent = nullptr);
    /// Registers the bus name and both objects. False when the bus is not there or the name is taken.
    bool registerOnBus();

    QList<DesktopSearchEntry> search(const QString &query);
    std::optional<DesktopSearchEntry> entry(const QString &id) const;

Q_SIGNALS:
    /// A result was chosen; `query` is what was typed.
    void activated(const QString &id, const QString &query);

private:
    Provider m_provider;
    QHash<QString, DesktopSearchEntry> m_last;
};

class KRunnerAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.krunner1")
public:
    KRunnerAdaptor(QObject *object, DesktopSearch *search);

public Q_SLOTS:
    KRunnerActions Actions();
    KRunnerMatches Match(const QString &query);
    void Run(const QString &matchId, const QString &actionId);
    void Teardown();

private:
    DesktopSearch *m_search;
    QString m_query;
};

class GnomeSearchAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.gnome.Shell.SearchProvider2")
public:
    GnomeSearchAdaptor(QObject *object, DesktopSearch *search);

public Q_SLOTS:
    QStringList GetInitialResultSet(const QStringList &terms);
    QStringList GetSubsearchResultSet(const QStringList &previousResults, const QStringList &terms);
    QList<QVariantMap> GetResultMetas(const QStringList &identifiers);
    void ActivateResult(const QString &identifier, const QStringList &terms, uint timestamp);
    void LaunchSearch(const QStringList &terms, uint timestamp);

private:
    DesktopSearch *m_search;
};

QDBusArgument &operator<<(QDBusArgument &argument, const KRunnerMatch &match);
const QDBusArgument &operator>>(const QDBusArgument &argument, KRunnerMatch &match);
QDBusArgument &operator<<(QDBusArgument &argument, const KRunnerAction &action);
const QDBusArgument &operator>>(const QDBusArgument &argument, KRunnerAction &action);

} // namespace ncp::platform

Q_DECLARE_METATYPE(ncp::platform::KRunnerMatch)
Q_DECLARE_METATYPE(ncp::platform::KRunnerAction)
