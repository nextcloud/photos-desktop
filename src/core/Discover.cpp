// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Discover.h"

#include "net/LabelsApi.h"
#include "store/DiscoverStore.h"
#include "store/LabelSync.h"
#include "store/Outbox.h"
#include "store/Sqlite.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcDiscover, "ncp.discover")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {

double now()
{
    return double(QDateTime::currentMSecsSinceEpoch()) / 1000.0;
}

/// What a worker reports back.
struct Outcome
{
    QString error;
    /// The Recognize key the worker ended up using (fetched again when the old one was refused or old).
    QString key;
    bool keyRefused = false;
    bool ok = false;
};

/// A Recognize key is valid 24 hours: fetched again after 20 (`photos-server-api.md` §13.1).
constexpr double keyLifetime = 20 * 3600;

/// Runs `call` with the Recognize key; when the server refuses it (403), fetches a fresh key once and tries again.
template<typename F>
void withRecognizeKey(const net::LabelsApi &api, Outcome &outcome, double keyAge, bool companion, F call)
{
    if (outcome.key.isEmpty() || keyAge > keyLifetime) {
        try {
            if (const QString fresh = api.fetchRecognizeKey(companion); !fresh.isEmpty())
                outcome.key = fresh;
        } catch (const net::NetworkError &error) {
            if (error.kind() == net::NetworkError::Kind::Cancelled || error.kind() == net::NetworkError::Kind::Unauthorized)
                throw;
        }
    }
    try {
        call(outcome.key);
    } catch (const net::NetworkError &error) {
        if (error.kind() != net::NetworkError::Kind::Forbidden)
            throw;
        const QString fresh = api.fetchRecognizeKey(companion);
        if (fresh.isEmpty() || fresh == outcome.key) {
            outcome.keyRefused = true;
            throw;
        }
        outcome.key = fresh;
        try {
            call(outcome.key);
        } catch (const net::NetworkError &again) {
            if (again.kind() == net::NetworkError::Kind::Forbidden)
                outcome.keyRefused = true;
            throw;
        }
    }
}

QList<FileId> toIds(const QVariantList &list)
{
    QList<FileId> result;
    for (const auto &value : list)
        result.append(value.toLongLong());
    return result;
}

} // namespace

Discover *Discover::of(Session *session)
{
    if (!session)
        return nullptr;
    if (auto *existing = session->findChild<Discover *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    return new Discover(session);
}

Discover::Discover(Session *session)
    : QObject(session)
    , m_session(session)
{
    m_recognizeKey = session->features().recognizeApiKey;
    m_recognizeKeyAt = session->features().detectedAt;
    // Labels follow the library: after a sync, when due, and every 30 minutes.
    connect(session, &Session::syncChanged, this, [this] {
        if (m_session && !m_session->syncing() && now() - m_lastLabelRun >= store::LabelSync::interval)
            refreshLabels(false);
    });
    connect(session, &Session::featuresChanged, this, [this] {
        if (m_session && !m_session->features().recognizeApiKey.isEmpty() && m_recognizeKey.isEmpty()) {
            m_recognizeKey = m_session->features().recognizeApiKey;
            m_recognizeKeyAt = m_session->features().detectedAt;
        }
    });
    m_timer.setInterval(int(store::LabelSync::interval * 1000));
    connect(&m_timer, &QTimer::timeout, this, [this] { refreshLabels(false); });
    m_timer.start();
}

void Discover::begin()
{
    ++m_running;
    Q_EMIT stateChanged();
}

void Discover::end()
{
    m_running = std::max(0, m_running - 1);
    Q_EMIT stateChanged();
}

QString Discover::recognizeKey() const
{
    return m_recognizeKey;
}

void Discover::keyUsed(const QString &key)
{
    if (key != m_recognizeKey) {
        m_recognizeKey = key;
        m_recognizeKeyAt = now();
    }
}

void Discover::refreshLabels(bool force)
{
    if (!m_session || m_labelsRunning)
        return;
    const auto &features = m_session->features();
    const bool tags = features.has(ServerFeature::Systemtags);
    const bool people = features.has(ServerFeature::Recognize);
    if (!tags && !people)
        return;
    m_labelsRunning = true;
    m_lastLabelRun = now();
    begin();
    const auto connection = m_session->connection();
    const QString path = m_session->databasePath();
    const bool companion = features.has(ServerFeature::RecognizeKeyAPI);
    const double keyAge = now() - m_recognizeKeyAt;
    Outcome start;
    start.key = m_recognizeKey;
    auto future = QtConcurrent::run([=]() mutable -> Outcome {
        Outcome outcome = start;
        try {
            store::AccountStore db(path);
            const net::LabelsApi api(connection);
            store::LabelSync sync(db, api);
            if (!force && !sync.isDue(now())) {
                outcome.ok = true;
                return outcome;
            }
            if (force && sync.hasPendingOperations()) {
                outcome.ok = true;
                return outcome;
            }
            if (people) {
                // A second try (fresh key) lists the tags again; their files are only read when counts changed.
                try {
                    withRecognizeKey(api, outcome, keyAge, companion, [&](const QString &key) { sync.refresh(tags, true, key, now()); });
                } catch (const net::NetworkError &error) {
                    if (!outcome.keyRefused)
                        throw;
                    qCInfo(lcDiscover) << "Recognize refused the key:" << error.description();
                    sync.refresh(tags, false, {}, now());
                }
            } else {
                sync.refresh(tags, false, {}, now());
            }
            outcome.ok = true;
        } catch (const net::NetworkError &error) {
            if (error.kind() != net::NetworkError::Kind::Cancelled)
                outcome.error = error.description();
        } catch (const store::SqlError &error) {
            outcome.error = error.message();
        }
        return outcome;
    });
    future.then(this, [this, people](const Outcome &outcome) {
        m_labelsRunning = false;
        if (people) {
            keyUsed(outcome.key);
            const int state = outcome.keyRefused ? PeopleKeyMissing : outcome.ok ? PeopleReady : PeopleFailed;
            if (state != m_peopleState) {
                m_peopleState = state;
                Q_EMIT stateChanged();
            }
        }
        if (!outcome.error.isEmpty() && !outcome.keyRefused)
            qCWarning(lcDiscover) << "label refresh failed:" << outcome.error;
        end();
    });
}

void Discover::refreshTag(qint64 tagId)
{
    if (!m_session || !m_session->features().has(ServerFeature::Systemtags))
        return;
    begin();
    const auto connection = m_session->connection();
    const QString path = m_session->databasePath();
    auto future = QtConcurrent::run([=]() -> QString {
        try {
            const net::LabelsApi api(connection);
            const auto items = api.tagContent(tagId);
            store::AccountStore db(path);
            store::DiscoverStore labels(db);
            QList<FileId> ids;
            for (const auto &item : items)
                ids.append(item.fileId);
            const auto indexed = labels.indexedAmong(ids);
            std::vector<MediaItem> extra;
            for (const auto &item : items) {
                if (!indexed.contains(item.fileId) && !item.isLivePhotoVideo)
                    extra.push_back(item);
            }
            // Never while tag changes wait in the outbox: they would be taken away again.
            if (store::LabelSync(db, api).hasPendingOperations())
                return {};
            labels.setTagMembers(tagId, QSet<FileId>(ids.begin(), ids.end()), extra);
        } catch (const net::NetworkError &error) {
            if (error.kind() != net::NetworkError::Kind::Cancelled)
                return error.description();
        } catch (const store::SqlError &error) {
            return error.message();
        }
        return {};
    });
    future.then(this, [this](const QString &error) {
        if (!error.isEmpty() && m_session)
            Q_EMIT m_session->message(tr("Couldn't load the tag: %1").arg(error));
        end();
    });
}

void Discover::refreshPerson(const QString &name)
{
    if (!m_session || !m_session->features().has(ServerFeature::Recognize) || name.isEmpty())
        return;
    begin();
    const auto connection = m_session->connection();
    const QString path = m_session->databasePath();
    const bool companion = m_session->features().has(ServerFeature::RecognizeKeyAPI);
    const double keyAge = now() - m_recognizeKeyAt;
    Outcome start;
    start.key = m_recognizeKey;
    auto future = QtConcurrent::run([=]() -> Outcome {
        Outcome outcome = start;
        try {
            const net::LabelsApi api(connection);
            std::vector<net::PersonPhoto> photos;
            withRecognizeKey(api, outcome, keyAge, companion, [&](const QString &key) { photos = api.personPhotos(name, key); });
            store::AccountStore db(path);
            store::DiscoverStore labels(db);
            QList<FileId> ids;
            for (const auto &photo : photos)
                ids.append(photo.item.fileId);
            const auto indexed = labels.indexedAmong(ids);
            std::vector<store::PersonMember> members;
            std::vector<MediaItem> extra;
            for (const auto &photo : photos) {
                // create-finish: with the face box (it was dropped here, so opening a person lost the boxes that
                // sticker packs and "Through the Years" need).
                members.push_back({photo.detectionId, photo.childName, photo.item.fileId, photo.box});
                if (!indexed.contains(photo.item.fileId))
                    extra.push_back(photo.item);
            }
            labels.setPersonMembers(name, members, extra);
            outcome.ok = true;
        } catch (const net::NetworkError &error) {
            if (error.kind() != net::NetworkError::Kind::Cancelled)
                outcome.error = error.description();
        } catch (const store::SqlError &error) {
            outcome.error = error.message();
        }
        return outcome;
    });
    future.then(this, [this](const Outcome &outcome) {
        keyUsed(outcome.key);
        if (outcome.keyRefused && m_peopleState != PeopleKeyMissing) {
            m_peopleState = PeopleKeyMissing;
            Q_EMIT stateChanged();
        } else if (!outcome.error.isEmpty() && m_session) {
            Q_EMIT m_session->message(tr("Couldn't load the person's photos: %1").arg(outcome.error));
        }
        end();
    });
}

void Discover::renamePerson(const QString &name, const QString &newName)
{
    const QString clean = newName.trimmed();
    if (!m_session || clean.isEmpty() || clean == name)
        return;
    bool numeric = false;
    clean.toLongLong(&numeric);
    if (numeric || clean.contains(u'/')) {
        Q_EMIT m_session->message(tr("A name can't be only a number or contain “/”."));
        return;
    }
    begin();
    const auto connection = m_session->connection();
    const QString path = m_session->databasePath();
    const bool companion = m_session->features().has(ServerFeature::RecognizeKeyAPI);
    const double keyAge = now() - m_recognizeKeyAt;
    Outcome start;
    start.key = m_recognizeKey;
    auto future = QtConcurrent::run([=]() -> Outcome {
        Outcome outcome = start;
        try {
            const net::LabelsApi api(connection);
            withRecognizeKey(api, outcome, keyAge, companion, [&](const QString &key) { api.renamePerson(name, clean, key); });
            store::AccountStore db(path);
            store::DiscoverStore(db).renamePerson(name, clean);
            outcome.ok = true;
        } catch (const net::NetworkError &error) {
            outcome.error = error.kind() == net::NetworkError::Kind::Forbidden
                                ? tr("There is a person named “%1” already.").arg(clean)
                                : error.description();
        } catch (const store::SqlError &error) {
            outcome.error = error.message();
        }
        return outcome;
    });
    future.then(this, [this, name, clean](const Outcome &outcome) {
        keyUsed(outcome.key);
        if (outcome.ok)
            Q_EMIT personRenamed(name, clean);
        else if (m_session)
            Q_EMIT m_session->message(tr("Couldn't rename: %1").arg(outcome.error));
        end();
    });
}

void Discover::loadAssignableTags()
{
    if (!m_session || !m_session->features().has(ServerFeature::Systemtags))
        return;
    begin();
    const auto connection = m_session->connection();
    const QString path = m_session->databasePath();
    auto future = QtConcurrent::run([=]() -> QString {
        try {
            const auto tags = net::LabelsApi(connection).assignableTags();
            std::vector<store::TagRow> rows;
            for (const auto &tag : tags)
                rows.push_back({tag.id, tag.name, tag.isUserVisible, tag.isUserAssignable, tag.canAssign, 0, {}, tag.color});
            store::AccountStore db(path);
            store::DiscoverStore(db).mergeTags(rows, true);
        } catch (const net::NetworkError &error) {
            if (error.kind() != net::NetworkError::Kind::Cancelled)
                return error.description();
        } catch (const store::SqlError &error) {
            return error.message();
        }
        return {};
    });
    future.then(this, [this](const QString &error) {
        if (!error.isEmpty())
            qCWarning(lcDiscover) << "tag list failed:" << error;
        end();
    });
}

void Discover::changeTags(const QVariantList &fileIds, const QVariantList &addTagIds, const QVariantList &removeTagIds)
{
    if (!m_session)
        return;
    const auto ids = toIds(fileIds);
    if (ids.isEmpty())
        return;
    try {
        auto &db = m_session->store();
        store::DiscoverStore labels(db);
        QHash<qint64, store::TagRow> tags;
        for (auto &tag : labels.tags(false))
            tags.insert(tag.id, tag);
        auto enqueue = [&](store::PendingOperation::Kind kind, const QVariantList &tagIds) {
            for (const auto &value : tagIds) {
                const qint64 tagId = value.toLongLong();
                const auto tag = tags.value(tagId);
                if (tag.id == 0)
                    continue;
                const auto members = labels.tagMembersAmong(tagId, ids);
                for (const auto fileId : ids) {
                    const bool has = members.contains(fileId);
                    if (has == (kind == store::PendingOperation::Kind::TagAssign))
                        continue;
                    store::PendingOperation op;
                    op.kind = kind;
                    op.fileId = fileId;
                    op.payload[u"tagId"_s] = tagId;
                    op.payload[u"tagName"_s] = tag.name;
                    op.payload[u"userVisible"_s] = tag.isUserVisible;
                    op.payload[u"userAssignable"_s] = tag.isUserAssignable;
                    op.payload[u"canAssign"_s] = tag.canAssign;
                    store::OutboxQueue::enqueue(db, op);
                }
            }
        };
        enqueue(store::PendingOperation::Kind::TagAssign, addTagIds);
        enqueue(store::PendingOperation::Kind::TagUnassign, removeTagIds);
    } catch (const store::SqlError &error) {
        Q_EMIT m_session->message(error.message());
    }
    Q_EMIT m_session->outboxRunRequested();
}

void Discover::createTag(const QString &name, const QVariantList &fileIds)
{
    const QString clean = name.trimmed();
    if (!m_session || clean.isEmpty())
        return;
    begin();
    const auto connection = m_session->connection();
    const QString path = m_session->databasePath();
    auto future = QtConcurrent::run([=]() -> std::pair<qint64, QString> {
        try {
            const auto tag = net::LabelsApi(connection).createTag(clean);
            store::AccountStore db(path);
            store::DiscoverStore(db).mergeTags(
                {{tag.id, tag.name, tag.isUserVisible, tag.isUserAssignable, tag.canAssign, 0, {}, tag.color}});
            return {tag.id, {}};
        } catch (const net::NetworkError &error) {
            return {0, error.description()};
        } catch (const store::SqlError &error) {
            return {0, error.message()};
        }
    });
    future.then(this, [this, clean, fileIds](const std::pair<qint64, QString> &result) {
        if (result.first > 0) {
            if (!fileIds.isEmpty())
                changeTags(fileIds, {result.first}, {});
            Q_EMIT tagCreated(result.first, clean);
        } else if (m_session) {
            Q_EMIT m_session->message(tr("Couldn't create the tag: %1").arg(result.second));
        }
        end();
    });
}

QVariantMap Discover::tagUsage(const QVariantList &fileIds)
{
    QVariantMap result;
    if (!m_session)
        return result;
    try {
        const auto usage = store::DiscoverStore(m_session->store()).tagUsage(toIds(fileIds));
        for (auto it = usage.cbegin(); it != usage.cend(); ++it)
            result.insert(QString::number(it.key()), it.value());
    } catch (const store::SqlError &error) {
        qCWarning(lcDiscover) << error.message();
    }
    return result;
}

} // namespace ncp::core
