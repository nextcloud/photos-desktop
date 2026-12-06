// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported in spirit from photos-apple: PhotosCore/SessionModel+Family.swift, PhotosNetworking/Family/FamilyFolders.swift.

#include "FamilyModel.h"

#include "domain/DateText.h"
#include "net/PhotosApi.h"
#include "PreviewUrl.h"
#include "store/FamilyStore.h"
#include "store/Outbox.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QUrlQuery>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcFamily, "ncp.family")

using namespace Qt::StringLiterals;

namespace ncp::ui {

namespace {

const QString folderKey = u"family.folder"_s;
const QString membersKey = u"family.members"_s;
const QString modeKey = u"family.mode"_s;

struct FolderSearch
{
    QVariantList choices;
    QString error;
};

QString joinNames(const QStringList &names)
{
    if (names.size() <= 1)
        return names.value(0);
    return QCoreApplication::translate("FamilyModel", "%1 and %2", "Two or more names: \"Ben, Anna and Family\"")
        .arg(names.mid(0, names.size() - 1).join(u", "_s), names.last());
}

/// Folders shared with or by the user that the user can add files to (Apple FamilyFolders).
FolderSearch searchFolders(const net::ServerConnection &connection)
{
    FolderSearch result;
    QHash<QString, QVariantMap> found;
    try {
        net::OcsClient ocs(connection);
        // The user's own folder shares to people, groups and Teams (public links alone do not count).
        QHash<QString, QStringList> sharedWith;
        const auto own = ocs.request("GET", u"ocs/v2.php/apps/files_sharing/api/v1/shares"_s).toArray();
        for (const auto &value : own) {
            const auto share = value.toObject();
            const int type = share.value(u"share_type"_s).toInt();
            if (share.value(u"item_type"_s).toString() != u"folder" || (type != 0 && type != 1 && type != 7))
                continue;
            sharedWith[share.value(u"path"_s).toString()].append(share.value(u"share_with_displayname"_s).toString());
        }
        for (auto it = sharedWith.cbegin(); it != sharedWith.cend(); ++it) {
            found.insert(it.key(), {{u"path"_s, it.key()},
                                    {u"name"_s, QFileInfo(it.key()).fileName()},
                                    {u"label"_s, QCoreApplication::translate("FamilyModel", "Shared with %1").arg(joinNames(it.value()))}});
        }
        // Folders shared with the user, wherever they were moved; they need the create permission.
        QUrlQuery withMe;
        withMe.addQueryItem(u"shared_with_me"_s, u"true"_s);
        const auto received = ocs.request("GET", u"ocs/v2.php/apps/files_sharing/api/v1/shares"_s, withMe).toArray();
        for (const auto &value : received) {
            const auto share = value.toObject();
            if (share.value(u"item_type"_s).toString() != u"folder" || !(share.value(u"permissions"_s).toInt() & 4))
                continue;
            QString path = share.value(u"path"_s).toString();
            if (path.isEmpty())
                path = share.value(u"file_target"_s).toString();
            found.insert(path, {{u"path"_s, path},
                                {u"name"_s, QFileInfo(path).fileName()},
                                {u"label"_s, QCoreApplication::translate("FamilyModel", "Shared by %1")
                                                 .arg(share.value(u"displayname_owner"_s).toString())}});
        }
        // Team folders (group mounts) and shares at the top level.
        net::DavClient dav(connection);
        const auto shareTypes = dav::prop::oc(u"share-types");
        const auto resources = dav.propfind(connection.filesUrl(u"/"_s), 1,
                                            {dav::prop::resourceType, dav::prop::permissions, dav::prop::mountType, shareTypes,
                                             dav::prop::ownerDisplayName});
        for (const auto &resource : resources) {
            const auto path = connection.userPath(resource.href);
            if (!path || *path == u"/" || path->isEmpty() || !resource.isCollection())
                continue;
            QString clean = *path;
            if (clean.endsWith(u'/'))
                clean.chop(1);
            const QString permissions = resource.string(dav::prop::permissions).value_or(QString());
            const QString mount = resource.string(dav::prop::mountType).value_or(QString());
            if (!(permissions.contains(u'C') || permissions.contains(u'K')) || found.contains(clean))
                continue;
            if (mount == u"group") {
                found.insert(clean, {{u"path"_s, clean},
                                     {u"name"_s, QFileInfo(clean).fileName()},
                                     {u"label"_s, QCoreApplication::translate("FamilyModel", "Team folder")}});
            } else if (mount == u"shared") {
                found.insert(clean, {{u"path"_s, clean},
                                     {u"name"_s, QFileInfo(clean).fileName()},
                                     {u"label"_s, QCoreApplication::translate("FamilyModel", "Shared by %1")
                                                      .arg(resource.string(dav::prop::ownerDisplayName).value_or(QString()))}});
            }
        }
    } catch (const net::NetworkError &error) {
        result.error = error.description();
    }
    QStringList paths = found.keys();
    std::sort(paths.begin(), paths.end(), [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    for (const auto &path : paths)
        result.choices.append(found.value(path));
    return result;
}

/// The family folder's newest 1000 photos (when and where), by a DAV SEARCH scoped to it.
std::vector<domain::FamilyFolderMoment> folderMoments(const net::ServerConnection &connection, const QString &folder)
{
    std::vector<domain::FamilyFolderMoment> moments;
    try {
        net::DavClient dav(connection);
        dav::Search search;
        search.select = dav::prop::mediaIndex();
        search.scopes = {{connection.filesHref(folder), u"infinity"_s}};
        search.condition = dav::Condition::any({dav::Condition::like(dav::prop::contentType, u"image/%"_s),
                                                dav::Condition::like(dav::prop::contentType, u"video/%"_s)});
        search.orderBy = {{dav::prop::lastModified, true}};
        search.limit = 1000;
        for (const auto &resource : dav.search(search)) {
            if (const auto item = net::MediaParser::mediaItem(resource, connection))
                moments.push_back(domain::FamilyFolderMoment::of(*item));
        }
    } catch (const net::NetworkError &error) {
        qCInfo(lcFamily) << "family folder search failed:" << error.message();
    }
    return moments;
}

struct Computed
{
    std::vector<domain::FamilySuggestion> suggestions;
    QHash<qint64, MediaItem> previews;
};

/// The names in a folder (PROPFIND depth 1).
QSet<QString> namesIn(const net::ServerConnection &connection, const QString &folder)
{
    QSet<QString> names;
    net::DavClient dav(connection);
    for (const auto &resource : dav.propfind(connection.filesUrl(folder), 1, {dav::prop::resourceType}))
        names.insert(resource.lastPathComponent());
    return names;
}

} // namespace

QString FamilyModel::freeName(const QString &name, const QSet<QString> &taken)
{
    if (!taken.contains(name))
        return name;
    const QFileInfo info(name);
    const QString base = info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : u'.' + info.suffix();
    for (int number = 2;; ++number) {
        const QString candidate = base + u' ' + QString::number(number) + suffix;
        if (!taken.contains(candidate))
            return candidate;
    }
}

FamilyModel::FamilyModel(QObject *parent)
    : QObject(parent)
{
}

void FamilyModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    Q_EMIT settingsChanged();
    refresh();
}

QString FamilyModel::setting(const QString &key) const
{
    if (!m_session)
        return {};
    return m_session->store().syncValue(key).value_or(QString());
}

void FamilyModel::setSetting(const QString &key, const QString &value)
{
    if (m_session)
        m_session->store().setSyncValue(key, value.isEmpty() ? std::nullopt : std::optional<QString>(value));
}

QString FamilyModel::folder() const
{
    return setting(folderKey);
}

QStringList FamilyModel::members() const
{
    QStringList names;
    for (const auto &value : QJsonDocument::fromJson(setting(membersKey).toUtf8()).array())
        names.append(value.toString());
    return names;
}

QString FamilyModel::mode() const
{
    return setting(modeKey) == u"copy" ? u"copy"_s : u"move"_s;
}

void FamilyModel::setMode(const QString &value)
{
    setSetting(modeKey, value == u"copy" ? u"copy"_s : u"move"_s);
    Q_EMIT settingsChanged();
}

bool FamilyModel::folderOutsideLibrary() const
{
    if (!m_session || folder().isEmpty())
        return false;
    const QString path = folder();
    for (const auto &source : m_session->features().userConfig.photosSourceFolders) {
        if (path == source || path.startsWith(source.endsWith(u'/') ? source : source + u'/'))
            return false;
    }
    return true;
}

int FamilyModel::dismissedCount() const
{
    if (!m_session)
        return 0;
    return store::FamilyStore(m_session->store()).decisionCount(store::FamilyStore::Decision::Dismissed);
}

void FamilyModel::findFolders()
{
    if (!m_session || m_searchingFolders)
        return;
    m_searchingFolders = true;
    m_people.clear();
    for (const auto &[name, count] : store::FamilyStore(m_session->store()).namedPeople())
        m_people.append(QVariantMap{{u"name"_s, name}, {u"count"_s, count}});
    Q_EMIT choicesChanged();
    QtConcurrent::run([connection = m_session->connection()] { return searchFolders(connection); }).then(this, [this](const FolderSearch &result) {
        m_searchingFolders = false;
        m_folderChoices = result.choices;
        Q_EMIT choicesChanged();
        if (!result.error.isEmpty())
            Q_EMIT failed(result.error);
    });
}

void FamilyModel::setFolder(const QString &path)
{
    if (!m_session)
        return;
    QString clean = path.trimmed();
    if (clean.endsWith(u'/') && clean.size() > 1)
        clean.chop(1);
    if (clean == folder())
        return;
    // Choosing another folder starts over.
    store::FamilyStore(m_session->store()).forgetDecisions();
    setSetting(folderKey, clean);
    Q_EMIT settingsChanged();
    refresh();
}

void FamilyModel::setMembers(const QStringList &names)
{
    QJsonArray array;
    for (const auto &name : names)
        array.append(name);
    setSetting(membersKey, names.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact)));
    Q_EMIT settingsChanged();
    refresh();
}

QVariantList FamilyModel::idsOf(const QString &csv) const
{
    QVariantList ids;
    for (const auto &part : csv.split(u',', Qt::SkipEmptyParts))
        ids.append(part.toLongLong());
    return ids;
}

void FamilyModel::refresh()
{
    if (!m_session || folder().isEmpty()) {
        m_suggestions.clear();
        Q_EMIT suggestionsChanged();
        return;
    }
    if (m_loading) {
        m_again = true;
        return;
    }
    m_loading = true;
    Q_EMIT suggestionsChanged();
    const QString path = m_session->databasePath();
    const QString familyFolder = folder();
    const QStringList memberNames = members();
    QtConcurrent::run([path, familyFolder, memberNames, connection = m_session->connection()] {
        Computed computed;
        try {
            const auto moments = folderMoments(connection, familyFolder);
            store::AccountStore store(path, store::Database::Mode::ReadOnly);
            store::FamilyStore family(store);
            auto local = family.folderMoments(familyFolder);
            QList<store::FamilyStore::Day> days;
            QSet<QDate> seen;
            std::vector<domain::FamilyFolderMoment> all = moments;
            all.insert(all.end(), local.begin(), local.end());
            for (const auto &moment : all) {
                const QDateTime start = QDateTime(QDateTime::fromSecsSinceEpoch(qint64(moment.timestamp)).date(), QTime(0, 0));
                if (seen.contains(start.date()))
                    continue;
                seen.insert(start.date());
                days.append({start, start.addDays(1)});
            }
            const auto candidates = family.candidates(memberNames, days, familyFolder, {});
            const QSet<QString> members(memberNames.begin(), memberNames.end());
            computed.suggestions = domain::FamilySuggestions::suggestions(candidates, members, all, family.decidedFileIds());
            for (const auto &candidate : candidates)
                computed.previews.insert(candidate.item.fileId, candidate.item);
        } catch (const store::SqlError &error) {
            qCWarning(lcFamily) << error.message();
        }
        return computed;
    }).then(this, [this](const Computed &computed) {
        m_loading = false;
        m_suggestions.clear();
        const QLocale locale;
        for (const auto &suggestion : computed.suggestions) {
            QVariantList previews;
            QStringList ids;
            for (const auto id : suggestion.fileIds) {
                ids.append(QString::number(id));
                if (previews.size() < 4) {
                    const auto item = computed.previews.value(id);
                    previews.append(previewUrl(item.fileId, item.etag, 256, item.mimeType, {}, item.hasPreview));
                }
            }
            const int count = int(suggestion.fileIds.size());
            QString title, subtitle;
            if (suggestion.reason == domain::FamilySuggestion::Reason::SharedDay) {
                const QString day = domain::DateText::dayLabel(suggestion.date, {});
                title = suggestion.place.isEmpty() ? tr("%n photo(s) from %1", "", count).arg(day)
                                                   : tr("%n photo(s) from %1 on %2", "", count).arg(suggestion.place, day);
                subtitle = tr("The family folder has photos of that day");
            } else {
                title = tr("%n photo(s) of your family", "", count); // testdata: "These 1 photo show…" read wrong
                subtitle = domain::DateText::monthLabel(suggestion.date, {}) + u" · "_s + joinNames(suggestion.names);
            }
            m_suggestions.append(QVariantMap{{u"id"_s, suggestion.id()},
                                             {u"title"_s, title},
                                             {u"subtitle"_s, subtitle},
                                             {u"fileIds"_s, ids.join(u',')},
                                             {u"count"_s, count},
                                             {u"previews"_s, previews}});
        }
        Q_EMIT suggestionsChanged();
        if (m_again) {
            m_again = false;
            refresh();
        }
    });
}

void FamilyModel::dismiss(const QVariantList &fileIds)
{
    if (!m_session || fileIds.isEmpty())
        return;
    QList<FileId> ids;
    for (const auto &id : fileIds)
        ids.append(id.toLongLong());
    store::FamilyStore(m_session->store()).record(store::FamilyStore::Decision::Dismissed, ids);
    refresh();
}

void FamilyModel::forgetDismissed()
{
    if (!m_session)
        return;
    store::FamilyStore(m_session->store()).forgetDismissed();
    refresh();
}

void FamilyModel::share(const QVariantList &fileIds)
{
    if (!m_session || m_busy || fileIds.isEmpty() || folder().isEmpty())
        return;
    QList<FileId> ids;
    for (const auto &id : fileIds)
        ids.append(id.toLongLong());
    // Own photos only (the candidates are; this guards a stale list).
    std::vector<MediaItem> items;
    for (const auto &item : m_session->store().items(ids)) {
        if (item.isOwnStorage() && !item.isArchived)
            items.push_back(item);
    }
    if (items.empty())
        return;
    store::FamilyStore family(m_session->store());
    const auto peers = family.livePhotoVideos(ids);
    const bool move = mode() == u"move";
    const QString target = folder();
    m_busy = true;
    m_progressText = move ? tr("Moving %n photo(s)…", "", int(items.size())) : tr("Copying %n photo(s)…", "", int(items.size()));
    Q_EMIT busyChanged();

    struct Plan
    {
        MediaItem item;
        QString destination;
        QString peerPath;
        QString peerDestination;
    };
    struct Outcome
    {
        std::vector<Plan> plans;
        QString error;
    };
    QtConcurrent::run([connection = m_session->connection(), items, peers, move, target]() {
        Outcome outcome;
        try {
            QSet<QString> taken = namesIn(connection, target);
            net::DavClient dav(connection);
            for (const auto &item : items) {
                Plan plan;
                plan.item = item;
                const QString name = freeName(item.name, taken);
                taken.insert(name);
                plan.destination = target + u'/' + name;
                const QString peer = peers.value(item.fileId);
                if (!peer.isEmpty()) {
                    // The motion part follows the photo's new name.
                    const QString peerName = freeName(QFileInfo(name).completeBaseName() + u'.' + QFileInfo(peer).suffix(), taken);
                    taken.insert(peerName);
                    plan.peerPath = peer;
                    plan.peerDestination = target + u'/' + peerName;
                }
                if (!move) {
                    // COPY without overwrite; a name taken meanwhile gets the next number.
                    auto copyOne = [&](const QString &from, QString &to) {
                        for (int attempt = 0; attempt < 5; ++attempt) {
                            try {
                                dav.copy(connection.filesUrl(from), connection.filesUrl(to), false);
                                return;
                            } catch (const net::NetworkError &error) {
                                if (error.kind() != net::NetworkError::Kind::PreconditionFailed)
                                    throw;
                                const QString fresh = freeName(QFileInfo(to).fileName(), taken);
                                taken.insert(fresh);
                                to = target + u'/' + fresh;
                            }
                        }
                    };
                    copyOne(item.path, plan.destination);
                    if (!plan.peerPath.isEmpty())
                        copyOne(plan.peerPath, plan.peerDestination);
                }
                outcome.plans.push_back(plan);
            }
        } catch (const net::NetworkError &error) {
            outcome.error = error.description();
        }
        return outcome;
    }).then(this, [this, move, target](const Outcome &outcome) {
        m_busy = false;
        m_progressText.clear();
        Q_EMIT busyChanged();
        if (!m_session)
            return;
        QList<FileId> done;
        if (move) {
            // Through the outbox: the index changes at once, the server follows (retried, in order per file).
            for (const auto &plan : outcome.plans) {
                auto enqueueMove = [&](FileId fileId, const QString &path, const QString &etag, const QString &destination) {
                    store::PendingOperation op;
                    op.kind = store::PendingOperation::Kind::Move;
                    op.fileId = fileId;
                    op.path = path;
                    op.etag = etag;
                    op.payload[u"destination"_s] = destination;
                    store::OutboxQueue::enqueue(m_session->store(), op);
                };
                try {
                    enqueueMove(plan.item.fileId, plan.item.path, plan.item.etag, plan.destination);
                    if (!plan.peerPath.isEmpty() && plan.item.livePhotoPeer)
                        enqueueMove(*plan.item.livePhotoPeer, plan.peerPath, QString(), plan.peerDestination);
                    done.append(plan.item.fileId);
                } catch (const store::SqlError &error) {
                    qCWarning(lcFamily) << error.message();
                }
            }
            Q_EMIT m_session->outboxRunRequested();
        } else {
            for (const auto &plan : outcome.plans)
                done.append(plan.item.fileId);
            m_session->syncNow();
        }
        if (!done.isEmpty())
            store::FamilyStore(m_session->store())
                .record(move ? store::FamilyStore::Decision::Moved : store::FamilyStore::Decision::Copied, done);
        if (!outcome.error.isEmpty())
            Q_EMIT failed(outcome.error);
        if (!done.isEmpty())
            Q_EMIT shared(int(done.size()), move, target);
        refresh();
    });
}

} // namespace ncp::ui
