// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SimilarService.h"

#include "media/Decoders.h"
#include "media/ImagePipeline.h"
#include "store/Sqlite.h"

#include <QFileInfo>
#include <QLoggingCategory>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

Q_LOGGING_CATEGORY(lcSimilar, "ncp.similar")

using namespace Qt::StringLiterals;

namespace ncp::core {

namespace {
/// Photos analysed per pass, and the pause between passes (a trickle, at background priority).
constexpr int batch = 24;
constexpr int interval = 1500;
/// After this many passes without anything to do, the pause grows to `idleInterval`.
constexpr int idleInterval = 30'000;

media::ImageKey previewKey(FileId fileId, const QString &etag, const QString &mime, bool hasPreview)
{
    media::ImageKey key;
    key.fileId = fileId;
    key.etag = etag;
    key.bucket = 256;
    key.mimeType = mime;
    key.hasPreview = hasPreview;
    return key;
}

std::optional<domain::SimilarPrint> analyse(const QString &path)
{
    const QImage image = media::decodeFile(path, 256);
    if (image.isNull())
        return std::nullopt;
    return domain::Similarity::print(SimilarService::pixels(image));
}

QThreadPool &pool()
{
    static QThreadPool *instance = [] {
        auto *p = new QThreadPool;
        p->setMaxThreadCount(1);
        p->setThreadPriority(QThread::LowPriority);
        return p;
    }();
    return *instance;
}
} // namespace

SimilarService *SimilarService::of(Session *session)
{
    if (!session)
        return nullptr;
    if (auto *existing = session->findChild<SimilarService *>(QString(), Qt::FindDirectChildrenOnly))
        return existing;
    return new SimilarService(session);
}

domain::CullPixels SimilarService::pixels(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_RGBA8888);
    QByteArray bytes(qsizetype(image.width()) * image.height() * 4, Qt::Uninitialized);
    const qsizetype row = qsizetype(image.width()) * 4;
    for (int y = 0; y < image.height(); ++y)
        memcpy(bytes.data() + y * row, image.constScanLine(y), size_t(row));
    return domain::CullPixels(image.width(), image.height(), bytes);
}

SimilarService::SimilarService(Session *session)
    : QObject(session)
    , m_session(session)
{
    qRegisterMetaType<Result>();
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &SimilarService::tick);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                if (!m_session || path != m_session->databasePath())
                    return;
                if (tables.contains(u"media"_s) || tables.contains(u"similarPrint"_s))
                    ++m_printsGeneration;
                if (tables.contains(u"media"_s))
                    m_pruneDue = true;
                if (tables.contains(u"media"_s) && m_idleTicks > 3) {
                    m_idleTicks = 0;
                    m_timer.start(interval);
                }
            });
    // A preview the server cannot make (and the pipeline gave up on) marks the photo as not analysable, so the
    // index completes.
    connect(session->pipeline(), &media::ImagePipeline::failed, this, [this](const QString &cacheKey, FileId fileId) {
        if (!m_session || !m_requested.remove(cacheKey))
            return;
        if (const auto item = m_session->store().item(fileId)) {
            try {
                store::CullStore(m_session->store()).savePrint(fileId, item->etag, std::nullopt);
            } catch (const store::SqlError &error) {
                qCWarning(lcSimilar) << error.message();
            }
        }
    });
    m_timer.start(interval * 2);
}

void SimilarService::setFill(bool fill)
{
    m_fill = std::max(0, m_fill + (fill ? 1 : -1));
    if (m_fill > 0) {
        m_idleTicks = 0;
        if (!m_running)
            m_timer.start(100);
    }
}

void SimilarService::tick()
{
    if (!m_session || m_running)
        return;
    m_running = true;
    const QString path = m_session->databasePath();
    const QString cache = m_session->pipeline()->cacheDirectory();
    const bool fill = m_fill > 0;
    // Prints of photos that left the index go once at the start and after the sync changed the index.
    const bool prune = std::exchange(m_pruneDue, false);
    struct Outcome
    {
        int analysed = 0;
        int done = 0;
        int all = 0;
        QList<media::ImageKey> wanted;
    };
    QtConcurrent::run(&pool(), [path, cache, fill, prune]() -> Outcome {
        Outcome outcome;
        try {
            store::AccountStore db(path);
            store::CullStore cull(db);
            if (prune)
                cull.prunePrints();
            for (const auto &p : cull.photosWithoutPrint(4000)) {
                const auto key = previewKey(p.id, p.etag, p.mimeType, p.hasPreview);
                const QString file = media::CachePaths::preview(cache, key);
                if (QFileInfo::exists(file)) {
                    cull.savePrint(p.id, p.etag, analyse(file));
                    if (++outcome.analysed >= batch)
                        break;
                } else if (fill && outcome.wanted.size() < batch) {
                    outcome.wanted.append(key);
                }
            }
            std::tie(outcome.done, outcome.all) = cull.printProgress();
        } catch (const store::SqlError &error) {
            qCWarning(lcSimilar) << error.message();
        }
        return outcome;
    }).then(this, [this](const Outcome &outcome) {
        m_running = false;
        if (!m_session)
            return;
        for (const auto &key : outcome.wanted) {
            m_requested.insert(key.cacheKey());
            m_session->pipeline()->request(key, -1);
        }
        const bool idle = outcome.analysed == 0 && outcome.wanted.isEmpty();
        m_idleTicks = idle ? m_idleTicks + 1 : 0;
        if (outcome.done != m_analysed || outcome.all != m_total) {
            m_analysed = outcome.done;
            m_total = outcome.all;
            Q_EMIT progressChanged();
        }
        m_timer.start(m_idleTicks > 3 ? idleInterval : interval);
    });
}

void SimilarService::search(FileId fileId)
{
    if (!m_session || fileId == 0)
        return;
    const QString path = m_session->databasePath();
    const QString cache = m_session->pipeline()->cacheDirectory();
    const quint64 generation = m_printsGeneration;
    auto prints = m_printsReadAt == generation ? m_prints : nullptr;
    QtConcurrent::run(
        [path, cache, fileId,
         prints]() mutable -> std::pair<Result, std::shared_ptr<const std::vector<store::CullStore::PrintRow>>> {
            Result result;
            result.source = fileId;
            try {
                store::AccountStore db(path);
                store::CullStore cull(db);
                auto source = cull.print(fileId);
                if (!source) {
                    // Never indexed: analysed on demand, its preview loaded if needed.
                    const auto item = db.item(fileId);
                    if (!item)
                        return {result, prints};
                    const auto key = previewKey(fileId, item->etag, item->mimeType, item->hasPreview);
                    const QString file = media::CachePaths::preview(cache, key);
                    if (!QFileInfo::exists(file)) {
                        result.waiting = true;
                        return {result, prints};
                    }
                    source = analyse(file);
                    cull.savePrint(fileId, item->etag, source);
                    prints.reset();
                    if (!source)
                        return {result, prints};
                }
                if (!prints)
                    prints = std::make_shared<const std::vector<store::CullStore::PrintRow>>(cull.prints());
                std::vector<std::pair<FileId, domain::SimilarPrint>> candidates;
                candidates.reserve(prints->size());
                double sourceDate = 0;
                QHash<FileId, const store::CullStore::PrintRow *> rows;
                for (const auto &row : *prints) {
                    candidates.emplace_back(row.id, row.print);
                    rows.insert(row.id, &row);
                    if (row.id == fileId)
                        sourceDate = row.date;
                }
                std::tie(result.compared, result.total) = cull.printProgress();
                const auto matches = domain::Similarity::nearest(*source, candidates, fileId);
                std::vector<std::tuple<FileId, double, double>> dated;
                for (const auto &m : matches) {
                    result.ids.append(m.id);
                    result.scores.append(m.score);
                    if (const auto *row = rows.value(m.id))
                        dated.emplace_back(m.id, row->date, m.score);
                }
                // The moment of the photo and its best shot (Apple: "Keep Best…").
                result.moment = domain::SimilarShots::moment(fileId, sourceDate, dated);
                if (result.moment.size() > 1) {
                    std::vector<domain::SimilarShots::Photo> shots;
                    for (const auto id : result.moment) {
                        const auto *row = rows.value(id);
                        if (!row)
                            continue;
                        domain::SimilarShots::Photo p;
                        p.id = id;
                        p.date = row->date;
                        p.print = row->print;
                        p.isFavorite = row->isFavorite;
                        p.size = row->size;
                        p.name = row->name;
                        p.directory = row->path.section(u'/', 0, -2);
                        p.canDelete = row->canDelete;
                        shots.push_back(std::move(p));
                    }
                    std::vector<std::vector<domain::SimilarShots::Photo>> grouped;
                    for (auto &shot : shots)
                        grouped.push_back({shot});
                    if (const auto group = domain::SimilarShots::group(grouped))
                        result.best = group->best;
                }
            } catch (const store::SqlError &error) {
                qCWarning(lcSimilar) << error.message();
            }
            return {result, prints};
        })
        .then(this,
              [this, fileId, generation](
                  const std::pair<Result, std::shared_ptr<const std::vector<store::CullStore::PrintRow>>> &outcome) {
                  if (!m_session)
                      return;
                  if (outcome.second && outcome.second != m_prints) {
                      m_prints = outcome.second;
                      m_printsReadAt = generation;
                  }
                  const auto &result = outcome.first;
                  if (result.waiting) {
                      const auto item = m_session->store().item(fileId);
                      if (item)
                          m_session->pipeline()->request(
                              previewKey(fileId, item->etag, item->mimeType, item->hasPreview), 2);
                  }
                  Q_EMIT searchFinished(result);
              });
}

void SimilarService::findGroups()
{
    if (!m_session)
        return;
    const QString path = m_session->databasePath();
    QtConcurrent::run(&pool(), [path]() -> std::vector<domain::SimilarShots::Group> {
        try {
            store::AccountStore db(path, store::Database::Mode::ReadOnly);
            // One pass over the library in time order, one shot's print compared with the one before.
            domain::SimilarShots::Builder builder;
            for (const auto &row : store::CullStore(db).prints()) {
                domain::SimilarShots::Photo p;
                p.id = row.id;
                p.date = row.date;
                p.print = row.print;
                p.isFavorite = row.isFavorite;
                p.size = row.size;
                p.name = row.name;
                p.directory = row.path.section(u'/', 0, -2);
                p.canDelete = row.canDelete;
                builder.add(p);
            }
            return builder.finish();
        } catch (const store::SqlError &error) {
            qCWarning(lcSimilar) << error.message();
            return {};
        }
    }).then(this, [this](const std::vector<domain::SimilarShots::Group> &groups) { Q_EMIT groupsReady(groups); });
}

} // namespace ncp::core
