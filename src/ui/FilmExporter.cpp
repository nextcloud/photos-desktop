// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FilmExporter.h"

#include "core/Session.h"
#include "domain/FilmScore.h"
#include "FilmController.h"
#include "media/FilmExportJob.h"
#include "media/FilmFrameRenderer.h"
#include "media/FilmScoreSynth.h"
#include "media/ImagePipeline.h"
#include "VideoController.h"

#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMediaFormat>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <atomic>
#include <utility>
#include <cmath>
#include <deque>

Q_LOGGING_CATEGORY(lcFilmExport, "ncp.ui.film.export")

using namespace Qt::StringLiterals;
using namespace ncp::domain;

namespace ncp::ui {

namespace {

/// The clips' files from the account's originals (downloaded when they are not cached).
class SessionClips : public media::FilmClipSource
{
public:
    explicit SessionClips(core::Session *session) : m_session(session) {}
    bool available() const override { return m_session; }
    QString cached(qint64 fileId) const override { return m_session ? m_session->cachedOriginal(fileId) : QString(); }
    void request(qint64 fileId, QObject *context, std::function<void(const QString &file)> done) override
    {
        if (!m_session) {
            done({});
            return;
        }
        auto ready = std::make_shared<QMetaObject::Connection>();
        auto failed = std::make_shared<QMetaObject::Connection>();
        *ready = QObject::connect(m_session, &core::Session::originalReady, context,
                                  [fileId, ready, failed, done](qint64 id, const QString &file) {
                                      if (id != fileId)
                                          return;
                                      QObject::disconnect(*ready);
                                      QObject::disconnect(*failed);
                                      done(file);
                                  });
        *failed = QObject::connect(m_session, &core::Session::originalFailed, context,
                                   [fileId, ready, failed, done](qint64 id) {
                                       if (id != fileId)
                                           return;
                                       QObject::disconnect(*ready);
                                       QObject::disconnect(*failed);
                                       done({});
                                   });
        m_session->requestOriginal(fileId);
    }

private:
    QPointer<core::Session> m_session;
};

} // namespace

std::unique_ptr<media::FilmExportJob> FilmExporter::newJob()
{
    auto job = std::make_unique<media::FilmExportJob>();
    using Phase = media::FilmExportJob::Phase;
    job->onProgress = [this](double progress, Phase phase) {
        switch (phase) {
        case Phase::Pictures:
            return setProgress(progress, tr("Preparing pictures…"));
        case Phase::Videos:
            return setProgress(progress, tr("Preparing videos…"));
        case Phase::Sound:
            return setProgress(progress, tr("Preparing sound…"));
        case Phase::Rendering:
            return setProgress(progress, tr("Rendering…"));
        case Phase::Finishing:
            return setProgress(progress, tr("Finishing…"));
        }
    };
    job->onFinished = [this](bool ok, const QString &error) {
        finish(ok ? QString() : (error.isEmpty() ? tr("The video could not be written.") : error));
    };
    return job;
}

FilmExporter::FilmExporter(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    m_codec = settings.value(u"films/exportCodec"_s, u"h264"_s).toString();
    m_resolution = settings.value(u"films/exportResolution"_s, 1080).toInt();
    if (!availableCodecs().contains(m_codec))
        m_codec = u"h264"_s;
}

FilmExporter::~FilmExporter() = default;

void FilmExporter::setController(FilmController *controller)
{
    if (m_controller == controller)
        return;
    m_controller = controller;
    Q_EMIT controllerChanged();
}

void FilmExporter::setResolution(int resolution)
{
    resolution = resolution <= 720 ? 720 : 1080;
    if (m_resolution == resolution)
        return;
    m_resolution = resolution;
    QSettings().setValue(u"films/exportResolution"_s, resolution);
    Q_EMIT settingsChanged();
}

void FilmExporter::setCodec(const QString &codec)
{
    if (m_codec == codec || !availableCodecs().contains(codec))
        return;
    m_codec = codec;
    QSettings().setValue(u"films/exportCodec"_s, codec);
    Q_EMIT settingsChanged();
}

QStringList FilmExporter::codecs() const
{
    return availableCodecs();
}

QStringList FilmExporter::availableCodecs()
{
    static const QStringList codecs = [] {
        QMediaFormat format(QMediaFormat::MPEG4);
        const auto supported = format.supportedVideoCodecs(QMediaFormat::Encode);
        QStringList result;
        if (supported.contains(QMediaFormat::VideoCodec::H264))
            result.append(u"h264"_s);
        if (supported.contains(QMediaFormat::VideoCodec::H265))
            result.append(u"hevc"_s);
        qCInfo(lcFilmExport) << "MP4 video codecs for export:" << result << "audio AAC:"
                             << format.supportedAudioCodecs(QMediaFormat::Encode).contains(QMediaFormat::AudioCodec::AAC);
        return result;
    }();
    return codecs;
}

QString FilmExporter::outputFolder() const
{
    return m_outputPath.isEmpty() ? QString() : QFileInfo(m_outputPath).absolutePath();
}

QString FilmExporter::soundNote() const
{
    // media-finish: own music, and the videos' own sound without music.
    if (m_controller && m_controller->soundtrack() == u"own")
        return tr("With your music “%1”.").arg(m_controller->ownMusicTitle());
    if (m_controller && m_controller->soundtrack() == u"none") {
        const auto &shots = m_controller->plan().shots();
        const bool videos = std::any_of(shots.begin(), shots.end(), [](const FilmShot &shot) { return shot.isVideo(); });
        return videos ? tr("No music; the videos keep their own sound.") : tr("The video has no music.");
    }
    if (!m_controller || m_controller->soundtrack() != u"style")
        return tr("The video has no music.");
    for (const auto &style : m_controller->styles()) {
        const auto map = style.toMap();
        if (map.value(u"id"_s) == m_controller->style())
            return tr("With the music of the %1 style.").arg(map.value(u"label"_s).toString());
    }
    return {};
}

QString FilmExporter::uniquePath(const QString &folder, const QString &title)
{
    QString base = title.trimmed();
    static const QRegularExpression forbidden(u"[\\\\/:*?\"<>|]"_s);
    base.replace(forbidden, u"-"_s);
    if (base.isEmpty())
        base = tr("Memory");
    QString candidate = folder + u'/' + base + u".mp4"_s;
    for (int n = 2; QFile::exists(candidate); ++n)
        candidate = folder + u'/' + base + u" (" + QString::number(n) + u").mp4";
    return candidate;
}

QByteArray FilmExporter::soundtrack(const QString &scoreFile, double duration, int rate)
{
    return media::FilmExportJob::soundtrack(scoreFile, duration, rate);
}

void FilmExporter::start(const QString &requestedPath)
{
    if (m_job || !m_controller || !m_controller->loaded() || m_controller->plan().segments().empty())
        return;
    if (availableCodecs().isEmpty()) {
        m_error = tr("This computer cannot write MP4 videos (no H.264 encoder).");
        Q_EMIT stateChanged();
        return;
    }
    auto job = newJob();
    QPointer<core::Session> session = m_controller->session();
    const FilmPlan &plan = m_controller->plan();
    const bool portrait = false;
    job->input.plan = plan;
    job->input.size = portrait ? QSize(m_resolution, m_resolution * 16 / 9) : QSize(m_resolution * 16 / 9, m_resolution);
    job->input.look = FilmStyles::look(m_controller->filmStyle());
    job->input.zoom = FilmStyles::zoom(m_controller->filmStyle());
    job->input.title = m_controller->title();
    job->input.subtitle = m_controller->subtitle();
    job->input.place = m_controller->place();
    job->input.focus = m_controller->focus();
    if (m_controller->soundtrack() == u"style")
        job->scoreFile = media::FilmScoreSynth::existingFile(FilmStyles::score(m_controller->filmStyle()));
    if (m_controller->soundtrack() == u"style" && job->scoreFile.isEmpty())
        job->scoreFile = media::FilmScoreSynth::file(FilmStyles::score(m_controller->filmStyle()));
    // media-finish: the user's own music; without music the videos keep their sound.
    if (m_controller->soundtrack() == u"own")
        job->musicFile = m_controller->ownMusicFile();
    job->clipSound = m_controller->soundtrack() == u"none";

    auto *pipeline = session ? session->pipeline() : nullptr;
    for (size_t i = 0; i < plan.shots().size(); ++i) {
        const auto &source = m_controller->sources()[i];
        media::ImageKey key;
        key.fileId = source.fileId;
        key.etag = source.etag;
        key.bucket = 4096;
        key.mimeType = source.mimeType;
        key.hasPreview = source.hasPreview;
        key.edit = pipeline ? pipeline->renditionTag(source.fileId) : QString();
        job->keys.push_back(key);
        const FilmShot &shot = plan.shots()[i];
        if (shot.kind == FilmShot::Kind::Video || shot.kind == FilmShot::Kind::LivePhoto) {
            job->clipShots.push_back(int(i));
            // A Live Photo's motion is its video half.
            job->clipFileIds.insert(int(i), shot.kind == FilmShot::Kind::LivePhoto ? source.livePeer : source.fileId);
        }
    }
    // The pictures are taken from the pipeline when they are ready (snapshotPictures), not from the render thread.
    job->pipeline = pipeline;
    if (session)
        job->clipSource = std::make_unique<SessionClips>(session);
    job->input.clipFrame = [clips = job->clips](int shot, double elapsed) -> QImage {
        const auto it = clips->constFind(shot);
        return it == clips->constEnd() ? QImage() : it->at(elapsed);
    };
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    begin(std::move(job), requestedPath.isEmpty() ? uniquePath(folder, m_controller->title()) : requestedPath, m_controller->title());
}

void FilmExporter::addCard(const QVariant &image)
{
    const QImage card = image.value<QImage>();
    if (!card.isNull())
        m_cards.push_back(card.convertToFormat(QImage::Format_RGB32));
}

void FilmExporter::startCards(const QString &title, const QString &requestedPath)
{
    std::vector<QImage> cards = std::exchange(m_cards, {});
    if (m_job || cards.empty())
        return;
    auto job = newJob();
    const FilmScore score(FilmMood::Cinematic);
    job->input.plan = FilmPlan::cards(int(cards.size()), score.rhythm());
    // Story-shaped (the cards' shape): 1080 × 1920.
    job->input.size = QSize(m_resolution, m_resolution * 16 / 9);
    job->input.card = [cards](int index) { return index >= 0 && size_t(index) < cards.size() ? cards[size_t(index)] : QImage(); };
    job->scoreFile = media::FilmScoreSynth::file(score.mood);
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    begin(std::move(job), requestedPath.isEmpty() ? uniquePath(folder, title) : requestedPath, title);
}

void FilmExporter::startFrames(const QString &title, double duration, QSize size, std::function<QImage(double)> frame,
                               const QString &requestedPath)
{
    if (m_job || !frame || duration <= 0 || size.isEmpty())
        return;
    if (availableCodecs().isEmpty()) {
        m_error = tr("This computer cannot write MP4 videos (no H.264 encoder).");
        Q_EMIT stateChanged();
        return;
    }
    auto job = newJob();
    // Even sizes: YUV 4:2:0 halves both sides.
    job->input.size = QSize(size.width() & ~1, size.height() & ~1);
    job->frames = std::move(frame);
    job->framesDuration = duration;
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    begin(std::move(job), requestedPath.isEmpty() ? uniquePath(folder, title) : requestedPath, title);
}

void FilmExporter::begin(std::unique_ptr<media::FilmExportJob> job, const QString &path, const QString &)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile::remove(path);
    job->path = path;
    job->hevc = m_codec == u"hevc";
    m_outputPath = path;
    m_error.clear();
    m_finished = false;
    m_job = std::move(job);
    Q_EMIT stateChanged();
    qCInfo(lcFilmExport) << "exporting" << m_job->duration() << "s at" << m_job->input.size << m_codec << "to" << path;
    m_job->start();
}

void FilmExporter::setProgress(double progress, const QString &phase)
{
    if (std::abs(progress - m_progress) < 0.002 && phase == m_phase)
        return;
    m_progress = progress;
    m_phase = phase;
    Q_EMIT progressChanged();
}

void FilmExporter::finish(const QString &error)
{
    if (!m_job)
        return;
    // Deleted later: this may be called from one of the job's own signal handlers.
    media::FilmExportJob *job = m_job.release();
    job->cancelled = true;
    job->space.wakeAll();
    QTimer::singleShot(0, this, [job] { delete job; });
    m_error = error;
    m_finished = error.isEmpty();
    if (!error.isEmpty()) {
        qCWarning(lcFilmExport) << "export failed:" << error;
        QFile::remove(m_outputPath);
    } else {
        qCInfo(lcFilmExport) << "exported" << m_outputPath << QFileInfo(m_outputPath).size() << "bytes";
    }
    setProgress(error.isEmpty() ? 1 : 0, error.isEmpty() ? tr("Done") : QString());
    Q_EMIT stateChanged();
}

void FilmExporter::cancel()
{
    if (!m_job)
        return;
    media::FilmExportJob *job = m_job.release();
    job->cancelled = true;
    job->space.wakeAll();
    job->recorder.stop();
    QTimer::singleShot(0, this, [job] { delete job; });
    QFile::remove(m_outputPath);
    m_outputPath.clear();
    m_finished = false;
    setProgress(0, {});
    Q_EMIT stateChanged();
}

QString FilmExporter::uploadCopy() const
{
    if (!m_finished || !QFile::exists(m_outputPath))
        return {};
    const QString root = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u"/film-uploads"_s;
    // Copies of earlier uploads, a day old: the upload queue is long done with them.
    QDirIterator old(root, QDir::Dirs | QDir::NoDotAndDotDot);
    while (old.hasNext()) {
        const QFileInfo info(old.next());
        if (info.lastModified().secsTo(QDateTime::currentDateTime()) > 86'400)
            QDir(info.absoluteFilePath()).removeRecursively();
    }
    const QString folder = root + u'/' + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!QDir().mkpath(folder))
        return {};
    const QString copy = folder + u'/' + QFileInfo(m_outputPath).fileName();
    return QFile::copy(m_outputPath, copy) ? copy : QString();
}

void FilmExporter::showInFolder() const
{
    if (!m_outputPath.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(outputFolder()));
}

} // namespace ncp::ui

namespace ncp::ui {

bool FilmExporter::saveImage(const QVariant &image, const QUrl &folder, const QString &name) const
{
    const QImage picture = image.value<QImage>();
    const QString directory = folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
    return !picture.isNull() && !directory.isEmpty() && picture.save(QDir(directory).filePath(name), "PNG");
}

} // namespace ncp::ui
