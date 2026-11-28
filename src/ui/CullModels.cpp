// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "CullModels.h"

#include "Models.h"

#include <QSettings>

using namespace Qt::StringLiterals;

namespace ncp::ui {

using domain::CullFlag;
using domain::CullMark;

namespace {

QList<FileId> toIds(const QVariantList &list)
{
    QList<FileId> ids;
    for (const auto &value : list) {
        const qint64 id = value.toLongLong();
        if (id > 0 && !ids.contains(id))
            ids.append(id);
    }
    return ids;
}

QString idKey(const QList<FileId> &ids)
{
    QStringList parts;
    for (const auto id : ids)
        parts << QString::number(id);
    return parts.join(u',');
}

QVariantList idList(const QList<FileId> &ids)
{
    QVariantList list;
    for (const auto id : ids)
        list << id;
    return list;
}

QString flagName(CullFlag flag)
{
    return flag == CullFlag::Pick ? u"pick"_s : flag == CullFlag::Reject ? u"reject"_s : u"none"_s;
}

} // namespace

// MARK: - CullActions

CullActions::CullActions(QObject *parent)
    : QObject(parent)
{
}

void CullActions::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_service)
        disconnect(m_service, nullptr, this, nullptr);
    m_session = session;
    m_service = core::CullService::of(session);
    if (m_service) {
        connect(m_service, &core::CullService::marksChanged, this, &CullActions::marksChanged);
        connect(m_service, &core::CullService::undoChanged, this, &CullActions::undoChanged);
        connect(m_service, &core::CullService::feedback, this, &CullActions::feedback);
    }
    Q_EMIT sessionChanged();
    Q_EMIT marksChanged();
    Q_EMIT undoChanged();
}

bool CullActions::autoAdvance() const
{
    return QSettings().value(u"culling/autoAdvance"_s, true).toBool();
}

void CullActions::setAutoAdvance(bool value)
{
    if (value == autoAdvance())
        return;
    QSettings().setValue(u"culling/autoAdvance"_s, value);
    Q_EMIT autoAdvanceChanged();
}

QString CullActions::undoText() const
{
    return m_service ? m_service->undoText() : tr("Undo Rating");
}

QString CullActions::markText(const CullMark &mark)
{
    QStringList parts;
    if (mark.flag == CullFlag::Pick)
        parts << tr("Pick");
    else if (mark.flag == CullFlag::Reject)
        parts << tr("Rejected");
    if (mark.rating > 0)
        parts << domain::CullTags::ratingName(mark.rating);
    return parts.join(u"  "_s);
}

QVariantMap CullActions::mark(qint64 fileId) const
{
    const CullMark m = m_service ? m_service->mark(fileId) : CullMark();
    return {{u"rating"_s, m.rating},
            {u"flag"_s, flagName(m.flag)},
            {u"stars"_s, m.rating > 0 ? domain::CullTags::ratingName(m.rating) : QString()},
            {u"text"_s, markText(m)},
            {u"empty"_s, m.isEmpty()}};
}

bool CullActions::isCullingKey(const QString &text, int modifiers)
{
    if (text.size() != 1)
        return false;
    // Bare keys only (Shift is how some layouts type digits); never with Ctrl/⌘, Alt or Meta.
    if (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return false;
    return domain::CullCommand::fromKey(text.at(0)).has_value();
}

bool CullActions::key(const QVariantList &fileIds, const QString &text)
{
    if (!m_service || text.size() != 1)
        return false;
    const auto command = domain::CullCommand::fromKey(text.at(0));
    const auto ids = toIds(fileIds);
    if (!command || ids.isEmpty())
        return false;
    m_service->apply(ids, *command);
    return true;
}

void CullActions::rate(const QVariantList &fileIds, int stars)
{
    if (m_service)
        m_service->apply(toIds(fileIds), domain::CullCommand::rate(stars));
}

void CullActions::flag(const QVariantList &fileIds, const QString &flag)
{
    if (!m_service)
        return;
    const CullFlag f = flag == u"pick" ? CullFlag::Pick : flag == u"reject" ? CullFlag::Reject : CullFlag::None;
    m_service->apply(toIds(fileIds), domain::CullCommand::ofFlag(f));
}

void CullActions::setMarks(const QVariantList &marks)
{
    if (!m_service)
        return;
    QHash<FileId, CullMark> targets;
    for (const auto &value : marks) {
        const auto map = value.toMap();
        const QString flag = map.value(u"flag"_s).toString();
        targets.insert(map.value(u"fileId"_s).toLongLong(),
                       CullMark(map.value(u"rating"_s).toInt(),
                                flag == u"pick" ? CullFlag::Pick : flag == u"reject" ? CullFlag::Reject : CullFlag::None));
    }
    m_service->setMarks(targets);
}

void CullActions::undo()
{
    if (m_service)
        m_service->undo();
}

QVariantList CullActions::rejectedFiles()
{
    return m_service ? idList(m_service->rejectedFiles()) : QVariantList();
}

QString CullActions::importKey(const QString &deviceId, const QString &relativePath, const QString &text)
{
    if (!m_service || text.size() != 1)
        return {};
    const auto command = domain::CullCommand::fromKey(text.at(0));
    if (!command)
        return importMarkText(deviceId, relativePath);
    const CullMark mark = command->applied(m_service->importMark(deviceId, relativePath));
    m_service->setImportMark(deviceId, relativePath, mark);
    return markText(mark);
}

QString CullActions::importMarkText(const QString &deviceId, const QString &relativePath) const
{
    return m_service ? markText(m_service->importMark(deviceId, relativePath)) : QString();
}

void CullActions::applyPendingMarks()
{
    if (m_service)
        m_service->applyPendingMarks();
}

// MARK: - SimilarSearch

SimilarSearch::SimilarSearch(QObject *parent)
    : QObject(parent)
{
    m_again.setSingleShot(true);
    connect(&m_again, &QTimer::timeout, this, &SimilarSearch::search);
}

SimilarSearch::~SimilarSearch()
{
    if (m_service)
        m_service->setFill(false);
}

void SimilarSearch::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_service) {
        disconnect(m_service, nullptr, this, nullptr);
        m_service->setFill(false);
    }
    m_session = session;
    m_service = core::SimilarService::of(session);
    if (m_service) {
        m_service->setFill(true);
        connect(m_service, &core::SimilarService::searchFinished, this, [this](const core::SimilarService::Result &result) {
            if (result.source != m_fileId)
                return;
            m_searching = false;
            if (!result.waiting) {
                m_result = result;
                m_key = idKey(result.ids);
            }
            Q_EMIT resultChanged();
            // While the index is incomplete the search runs again (Apple: every 6 s); a photo whose preview is
            // being fetched is tried again sooner.
            if (result.waiting)
                m_again.start(1500);
            else if (result.compared < result.total)
                m_again.start(6000);
        });
    }
    Q_EMIT sessionChanged();
    search();
}

void SimilarSearch::setFileId(qint64 fileId)
{
    if (m_fileId == fileId)
        return;
    m_fileId = fileId;
    m_result = {};
    m_key.clear();
    Q_EMIT fileIdChanged();
    Q_EMIT resultChanged();
    search();
}

void SimilarSearch::search()
{
    if (!m_service || m_fileId <= 0)
        return;
    m_searching = true;
    Q_EMIT resultChanged();
    m_service->search(m_fileId);
}

QVariantList SimilarSearch::others() const
{
    QVariantList list;
    if (m_result.best == 0)
        return list;
    for (const auto id : m_result.moment)
        if (id != m_result.best)
            list << id;
    return list;
}

// MARK: - SimilarShotsModel

SimilarShotsModel::SimilarShotsModel(QObject *parent)
    : QObject(parent)
{
}

SimilarShotsModel::~SimilarShotsModel()
{
    if (m_service)
        m_service->setFill(false);
}

void SimilarShotsModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_service) {
        disconnect(m_service, nullptr, this, nullptr);
        m_service->setFill(false);
    }
    m_session = session;
    m_service = core::SimilarService::of(session);
    if (m_service) {
        m_service->setFill(true);
        connect(m_service, &core::SimilarService::progressChanged, this, [this] {
            Q_EMIT progressChanged();
            // New prints can make new series: read them again every 48 photos and at the end.
            const int analysed = m_service->analysed();
            if (!m_loading && (analysed == m_service->total() || analysed - m_lastAnalysed >= 48))
                reload();
        });
        connect(m_service, &core::SimilarService::groupsReady, this, [this](const std::vector<domain::SimilarShots::Group> &groups) {
            m_loading = false;
            m_groups.clear();
            m_bytes = 0;
            for (const auto &g : groups) {
                m_bytes += double(g.bytes);
                if (m_groups.size() >= maxGroups)
                    continue;
                // The tiles: each file with its preview, shot by shot.
                QVariantList items;
                if (m_session) {
                    for (qsizetype shot = 0; shot < g.shots.size(); ++shot) {
                        for (const auto id : g.shots[shot]) {
                            const auto item = m_session->store().item(id);
                            if (!item)
                                continue;
                            items << QVariantMap{{u"fileId"_s, id},
                                                 {u"shot"_s, int(shot)},
                                                 {u"name"_s, item->name},
                                                 {u"size"_s, double(item->size)},
                                                 {u"canDelete"_s, item->isOwnStorage() || item->permissions.canDelete()},
                                                 {u"preview"_s, previewUrl(id, item->etag, 256, item->mimeType, {}, item->hasPreview)}};
                        }
                    }
                }
                QVariantList shots;
                for (const auto &shot : g.shots)
                    shots << idList(shot);
                const QString reason = g.reason == domain::SimilarShots::Group::Reason::Favorite ? tr("Favorite")
                                       : g.reason == domain::SimilarShots::Group::Reason::Sharpest ? tr("Sharpest")
                                                                                                    : tr("Middle of the series");
                m_groups << QVariantMap{{u"id"_s, g.ids.isEmpty() ? g.best : g.ids.first()},
                                        {u"ids"_s, idList(g.ids)},
                                        {u"shots"_s, shots},
                                        {u"best"_s, g.best},
                                        {u"kept"_s, idList(g.kept)},
                                        {u"others"_s, idList(g.others)},
                                        {u"bytes"_s, double(g.bytes)},
                                        {u"reason"_s, reason},
                                        {u"items"_s, items}};
            }
            Q_EMIT changed();
        });
    }
    Q_EMIT sessionChanged();
    Q_EMIT progressChanged();
    reload();
}

void SimilarShotsModel::reload()
{
    if (!m_service)
        return;
    m_lastAnalysed = m_service->analysed();
    m_loading = true;
    Q_EMIT changed();
    m_service->findGroups();
}

// MARK: - InsightsModel

InsightsModel::InsightsModel(QObject *parent)
    : QObject(parent)
{
    // Numbers refresh at most every 3 s while the camera data is read (Apple §16.5.1).
    m_refresh.setSingleShot(true);
    m_refresh.setInterval(3000);
    connect(&m_refresh, &QTimer::timeout, this, &InsightsModel::reload);
}

void InsightsModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_service)
        disconnect(m_service, nullptr, this, nullptr);
    m_session = session;
    m_service = core::InsightsService::of(session);
    if (m_service) {
        connect(m_service, &core::InsightsService::progressChanged, this, [this] {
            Q_EMIT progressChanged();
            if (!m_refresh.isActive())
                m_refresh.start();
        });
        connect(m_service, &core::InsightsService::summaryReady, this, &InsightsModel::apply);
        connect(m_service, &core::InsightsService::photosReady, this, [this](const QString &filter, const QList<FileId> &ids) {
            if (!m_titles.contains(filter))
                return;
            Q_EMIT photosReady(m_titles.take(filter), idKey(ids), int(ids.size()));
        });
        m_service->start();
    }
    Q_EMIT sessionChanged();
    Q_EMIT progressChanged();
    reload();
}

void InsightsModel::reload()
{
    if (m_service)
        m_service->summarize();
}

void InsightsModel::openPhotos(const QString &filter, const QString &title)
{
    if (!m_service)
        return;
    m_titles.insert(filter, title);
    m_service->photos(filter);
}

void InsightsModel::apply(const domain::InsightsSummary &summary)
{
    using domain::InsightsFilter;
    namespace PI = domain::PhotoInsights;
    m_summary = summary;
    m_loaded = true;
    auto named = [](const std::vector<domain::InsightsBar> &bars, InsightsFilter::Kind kind) {
        QVariantList list;
        for (const auto &bar : bars) {
            InsightsFilter f;
            f.kind = kind;
            f.name = bar.key;
            list << QVariantMap{{u"label"_s, bar.key}, {u"filter"_s, f.toString()}, {u"count"_s, bar.count}};
        }
        return list;
    };
    auto stops = [](const std::vector<domain::InsightsBar> &bars, InsightsFilter::Kind kind, QString (*text)(double)) {
        QVariantList list;
        for (const auto &bar : bars) {
            InsightsFilter f;
            f.kind = kind;
            f.stop = bar.stop;
            list << QVariantMap{{u"label"_s, text(bar.stop)}, {u"filter"_s, f.toString()}, {u"count"_s, bar.count}};
        }
        return list;
    };
    m_cameras = named(summary.cameras, InsightsFilter::Kind::Camera);
    m_lenses = named(summary.lenses, InsightsFilter::Kind::Lens);
    m_focal = stops(summary.focalLengths, InsightsFilter::Kind::FocalLength, &PI::focalText);
    m_apertures = stops(summary.apertures, InsightsFilter::Kind::Aperture, &PI::apertureText);
    m_isos = stops(summary.isos, InsightsFilter::Kind::Iso, &PI::isoText);
    m_shutter = stops(summary.shutterSpeeds, InsightsFilter::Kind::Shutter, &PI::shutterText);
    m_hours.clear();
    for (int hour = 0; hour < 24; ++hour) {
        InsightsFilter f;
        f.kind = InsightsFilter::Kind::Hour;
        f.hour = hour;
        m_hours << QVariantMap{{u"label"_s, QString::number(hour)}, {u"filter"_s, f.toString()},
                               {u"count"_s, summary.hours[size_t(hour)]}};
    }
    m_rates.clear();
    for (const auto &rate : summary.keeperRates) {
        InsightsFilter f;
        f.kind = InsightsFilter::Kind::Keepers;
        f.name = rate.lens;
        f.camera = rate.camera;
        m_rates << QVariantMap{{u"label"_s, rate.lens.isEmpty() ? rate.camera : rate.lens},
                               {u"filter"_s, f.toString()},
                               {u"count"_s, rate.keepers},
                               {u"total"_s, rate.total},
                               {u"rate"_s, rate.rate()}};
    }
    Q_EMIT summaryChanged();
}

// MARK: - CullEditorsModel

CullEditorsModel::CullEditorsModel(QObject *parent)
    : QObject(parent)
{
}

void CullEditorsModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_editors)
        disconnect(m_editors, nullptr, this, nullptr);
    m_session = session;
    m_editors = core::CullEditors::of(session);
    if (m_editors) {
        connect(m_editors, &core::CullEditors::sessionsChanged, this, &CullEditorsModel::sessionsChanged);
        connect(m_editors, &core::CullEditors::message, this, &CullEditorsModel::message);
    }
    Q_EMIT sessionChanged();
    Q_EMIT sessionsChanged();
    Q_EMIT saveAsCopyChanged();
}

void CullEditorsModel::setSaveAsCopy(bool copy)
{
    if (!m_editors || copy == saveAsCopy())
        return;
    m_editors->setSaveAsCopy(copy);
    Q_EMIT saveAsCopyChanged();
}

void CullEditorsModel::edit(qint64 fileId, const QString &editorId)
{
    if (m_editors)
        m_editors->edit(fileId, editorId);
}

void CullEditorsModel::done(qint64 fileId)
{
    if (m_editors)
        m_editors->done(fileId);
}

QString CullEditorsModel::localPath(qint64 fileId) const
{
    return m_editors ? m_editors->localPath(fileId) : QString();
}

} // namespace ncp::ui
