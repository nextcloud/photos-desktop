// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "FilmController.h"

#include "domain/FilmBeat.h" // media-finish
#include "domain/FilmScore.h"
#include "domain/FilmThroughYears.h"
#include "domain/FilmTravel.h"
#include "media/FilmAudio.h" // media-finish
#include "media/FilmFrameRenderer.h"
#include "media/FilmScoreSynth.h"
#include "store/AccountStore.h"
#include "ui/Models.h"
#include "ui/VideoController.h"

#include <QAccessible>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadStorage>
#include <QtConcurrent/QtConcurrentRun>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#endif
#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcFilm, "ncp.ui.film")

using namespace Qt::StringLiterals;
using namespace ncp::domain;

namespace ncp::ui {

namespace {

/// One read connection per worker thread and database file.
store::AccountStore &filmReader(const QString &path)
{
    static QThreadStorage<QHash<QString, store::AccountStore *>> storage;
    auto &map = storage.localData();
    auto *found = map.value(path);
    if (!found) {
        found = new store::AccountStore(path, store::Database::Mode::ReadOnly);
        map.insert(path, found);
    }
    return *found;
}

std::optional<FilmCrop> boxFromJson(const QString &json)
{
    const auto array = QJsonDocument::fromJson(json.toUtf8()).array();
    if (array.size() != 4)
        return std::nullopt;
    return FilmCrop{array[0].toDouble(), array[1].toDouble(), array[2].toDouble(), array[3].toDouble()};
}

struct Loaded
{
    std::vector<FilmShot> shots;
    std::vector<FilmShotSource> sources;
    QHash<qint64, std::vector<FilmCrop>> faces;
};

/// The shots of a memory, in the order taken; archived items are left out (also when archived after the memory was
/// computed), and so are a Live Photo's hidden video halves.
Loaded loadShots(const QString &databasePath, const QList<qint64> &ids)
{
    Loaded result;
    if (ids.isEmpty())
        return result;
    auto &db = filmReader(databasePath).db();
    auto s = db.prepare(u"SELECT fileId, kind, mimeType, name, etag, hasPreview, width, height, coalesce(capturedAt, modifiedAt), "
                        u"isFavorite, latitude, longitude, place, duration, livePhotoPeer FROM media "
                        u"WHERE isArchived = 0 AND isLivePhotoVideo = 0 AND fileId IN ("_s
                        + store::idList(ids) + u") ORDER BY coalesce(capturedAt, modifiedAt), fileId"_s);
    while (s.step()) {
        FilmShot shot;
        FilmShotSource source;
        shot.fileId = source.fileId = s.int64(0);
        const bool video = s.text(1) == u"video";
        source.mimeType = s.text(2);
        source.name = s.text(3);
        source.etag = s.text(4);
        source.hasPreview = s.boolean(5);
        source.width = s.isNull(6) ? 0 : s.integer(6);
        source.height = s.isNull(7) ? 0 : s.integer(7);
        shot.date = source.date = s.real(8);
        shot.isFavorite = s.boolean(9);
        shot.location = filmGeoPoint(s.isNull(10) ? std::nullopt : std::optional(s.real(10)),
                                     s.isNull(11) ? std::nullopt : std::optional(s.real(11)));
        shot.place = source.place = s.text(12);
        source.livePeer = s.isNull(14) ? 0 : s.int64(14);
        if (source.width > 0 && source.height > 0)
            shot.aspectRatio = double(source.width) / source.height;
        if (video && VideoController::canPlay(source.mimeType, source.name)) {
            shot.kind = FilmShot::Kind::Video;
            shot.clip = s.isNull(13) ? FilmPlan::longestClip : s.real(13);
        } else if (!video && source.livePeer > 0) {
            shot.kind = FilmShot::Kind::LivePhoto;
            shot.clip = FilmPlan::liveMotion;
        }
        result.shots.push_back(shot);
        result.sources.push_back(source);
    }
    // Recognize's face boxes: where the camera should look.
    auto f = db.prepare(u"SELECT fileId, box FROM personItem WHERE box IS NOT NULL AND fileId IN ("_s + store::idList(ids) + u')');
    while (f.step()) {
        if (const auto box = boxFromJson(f.text(1)))
            result.faces[f.int64(0)].push_back(*box);
    }
    return result;
}

/// The faces to frame: the larger ones (tiny faces in the background would pull the camera away), with room around them.
std::optional<FilmCrop> focusOf(const std::vector<FilmCrop> &faces)
{
    if (faces.empty())
        return std::nullopt;
    double largest = 0;
    for (const auto &face : faces)
        largest = std::max(largest, face.width * face.height);
    std::optional<FilmCrop> united;
    for (const auto &face : faces) {
        if (face.width * face.height >= largest * 0.25)
            united = united ? united->united(face) : face;
    }
    return united ? std::optional(united->expanded(1.8)) : std::nullopt;
}

QString kindName(FilmShot::Kind kind)
{
    switch (kind) {
    case FilmShot::Kind::Video: return u"video"_s;
    case FilmShot::Kind::LivePhoto: return u"live"_s;
    case FilmShot::Kind::Photo: return u"photo"_s;
    }
    return u"photo"_s;
}

QVariantMap rect(const FilmCrop &crop)
{
    return {{u"x"_s, crop.x}, {u"y"_s, crop.y}, {u"width"_s, crop.width}, {u"height"_s, crop.height}};
}

ThroughTheYears::Speed speedFrom(const QString &name)
{
    if (name == u"slow")
        return ThroughTheYears::Speed::Slow;
    if (name == u"fast")
        return ThroughTheYears::Speed::Fast;
    return ThroughTheYears::Speed::Normal;
}

constexpr int choiceLimit = 300;

} // namespace

FilmController::FilmController(QObject *parent)
    : QObject(parent)
    , m_reduceMotion(systemReducesMotion())
{
}

void FilmController::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
}

bool FilmController::systemReducesMotion()
{
    if (qEnvironmentVariableIsSet("NCP_REDUCE_MOTION"))
        return qEnvironmentVariableIntValue("NCP_REDUCE_MOTION") != 0;
#ifdef Q_OS_MACOS
    Boolean valid = false;
    const Boolean value = CFPreferencesGetAppBooleanValue(CFSTR("reduceMotion"), CFSTR("com.apple.universalaccess"), &valid);
    return valid && value;
#elif defined(Q_OS_WIN)
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0))
        return !animations;
    return false;
#elif defined(Q_OS_LINUX)
    // KDE: animation speed set to "instant".
    const QSettings kde(QDir::homePath() + u"/.config/kdeglobals"_s, QSettings::IniFormat);
    if (kde.value(u"KDE/AnimationDurationFactor"_s, 1.0).toDouble() == 0)
        return true;
    // GNOME: Settings › Accessibility › Reduce Animation.
    if (qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains(u"GNOME"_s, Qt::CaseInsensitive)) {
        QProcess gsettings;
        gsettings.start(u"gsettings"_s, {u"get"_s, u"org.gnome.desktop.interface"_s, u"enable-animations"_s});
        if (gsettings.waitForFinished(400))
            return gsettings.readAllStandardOutput().trimmed() == "false";
    }
    return false;
#else
    return false;
#endif
}

QString FilmController::serifFamily() const
{
    return media::filmSerifFamily();
}

// MARK: Loading

void FilmController::loadMemory(const QVariantMap &memory)
{
    stopClock();
    m_mode = u"memory"_s;
    m_memoryId = memory.value(u"memoryId"_s).toString();
    m_title = memory.value(u"title"_s).toString();
    m_subtitle = memory.value(u"subtitle"_s).toString();
    m_kind = memory.value(u"kind"_s).toString();
    m_coverId = memory.value(u"cover"_s).toLongLong();
    m_place.clear();
    m_problem.clear();
    QList<qint64> ids;
    for (const auto &part : memory.value(u"fileIds"_s).toString().split(u',', Qt::SkipEmptyParts))
        ids.append(part.toLongLong());
    restoreChoice();
    if (!m_session) {
        m_problem = tr("No account");
        Q_EMIT planChanged();
        return;
    }
    m_loading = true;
    m_loaded = false;
    Q_EMIT planChanged();
    const auto generation = ++m_generation;
    QtConcurrent::run([path = m_session->databasePath(), ids] {
        try {
            return loadShots(path, ids);
        } catch (const store::SqlError &error) {
            qCWarning(lcFilm) << "film:" << error.message();
            return Loaded{};
        }
    }).then(this, [this, generation](Loaded loaded) {
        if (generation != m_generation)
            return;
        m_shots = std::move(loaded.shots);
        m_sources = std::move(loaded.sources);
        m_focus.clear();
        for (const auto &source : m_sources)
            m_focus.push_back(focusOf(loaded.faces.value(source.fileId)));
        // A trip's title card names its places (the most photographed ones), unless the title already does.
        if (m_kind == u"trip") {
            QStringList names;
            for (const auto &shot : m_shots)
                names.append(shot.place);
            const QStringList ranked = TravelStats::ranked(names);
            const QString places = ranked.mid(0, 3).join(u" · "_s);
            if (!places.isEmpty() && !m_title.contains(ranked.value(0)))
                m_place = places;
        }
        m_loading = false;
        m_loaded = true;
        if (m_shots.empty())
            m_problem = tr("This memory has no photos to play.");
        rebuild(false);
        prepareMusic();
    });
}

void FilmController::loadThroughTheYears(const QString &person)
{
    stopClock();
    m_mode = u"throughTheYears"_s;
    m_person = person;
    m_memoryId = u"years:"_s + person;
    m_title = person;
    m_subtitle.clear();
    m_place.clear();
    m_problem.clear();
    restoreChoice();
    // The calm style's music plays (FS-1); the style picker is not offered.
    m_style = FilmStyle::Calm;
    if (!m_session) {
        m_problem = tr("No account");
        Q_EMIT planChanged();
        return;
    }
    m_loading = true;
    m_loaded = false;
    Q_EMIT planChanged();
    const auto generation = ++m_generation;
    QtConcurrent::run([path = m_session->databasePath(), person] {
        std::vector<FilmShotSource> faces;
        try {
            auto &db = filmReader(path).db();
            auto s = db.prepare(u"SELECT m.fileId, m.etag, m.mimeType, m.name, m.hasPreview, m.width, m.height, "
                                u"coalesce(m.capturedAt, m.modifiedAt), m.isFavorite, p.box FROM personItem p "
                                u"JOIN media m ON m.fileId = p.fileId WHERE p.person = ? AND m.isArchived = 0 "
                                u"AND m.kind = 'image' AND m.isLivePhotoVideo = 0"_s);
            s.bind(1, person);
            std::vector<ThroughTheYears::Sample> samples;
            QHash<qint64, FilmShotSource> byId;
            while (s.step()) {
                FilmShotSource source;
                source.fileId = s.int64(0);
                source.etag = s.text(1);
                source.mimeType = s.text(2);
                source.name = s.text(3);
                source.hasPreview = s.boolean(4);
                source.width = s.isNull(5) ? 0 : s.integer(5);
                source.height = s.isNull(6) ? 0 : s.integer(6);
                source.date = s.real(7);
                source.face = boxFromJson(s.text(9));
                const double aspect = source.width > 0 && source.height > 0 ? double(source.width) / source.height : 4.0 / 3;
                samples.push_back({source.fileId, source.date, source.face, s.boolean(8), aspect});
                byId.insert(source.fileId, source);
            }
            // Within a period the best face that can be lined up: without landmarks, a box wide enough to estimate the
            // eyes from.
            for (const auto &group : ThroughTheYears::candidates(samples)) {
                for (const auto &pick : group) {
                    const auto &source = byId[pick.sample.fileId];
                    if (source.face && source.face->width >= ThroughTheYears::smallestEstimatedFace && source.width > 0
                        && source.height > 0) {
                        faces.push_back(source);
                        break;
                    }
                }
            }
        } catch (const store::SqlError &error) {
            qCWarning(lcFilm) << "through the years:" << error.message();
        }
        return faces;
    }).then(this, [this, generation](std::vector<FilmShotSource> faces) {
        if (generation != m_generation)
            return;
        m_faces = std::move(faces);
        m_shots.clear();
        m_sources.clear();
        m_focus.clear();
        m_loading = false;
        m_loaded = true;
        if (int(m_faces.size()) < ThroughTheYears::minimumFrames) {
            m_problem = tr("There are not enough photos of %1 across time yet.").arg(m_person);
        } else {
            const CalendarContext calendar;
            const int first = calendar.year(calendar.fromSeconds(m_faces.front().date));
            const int last = calendar.year(calendar.fromSeconds(m_faces.back().date));
            m_subtitle = first == last ? QString::number(first) : QStringLiteral("%1 – %2").arg(first).arg(last);
        }
        rebuild(false);
        prepareMusic();
    });
}

void FilmController::rebuild(bool keepPlace)
{
    // The film is rebuilt from the picture it was at.
    std::optional<qint64> atFile;
    if (keepPlace && m_segment >= 0 && size_t(m_segment) < m_plan.segments().size()) {
        if (const auto shot = m_plan.shotIndex(m_plan.segments()[size_t(m_segment)]); shot && m_segment > 0)
            atFile = m_plan.shots()[size_t(*shot)].fileId;
    }
    if (m_mode == u"throughTheYears") {
        m_plan = m_faces.size() >= size_t(ThroughTheYears::minimumFrames)
                     ? ThroughTheYears::plan(int(m_faces.size()), speedFrom(m_speed))
                     : FilmPlan();
    } else {
        FilmPlan::Options options;
        if (m_coverId > 0)
            options.cover = m_coverId;
        options.style = m_style;
        options.flights = m_kind == u"trip";
        options.rhythm = m_soundtrack == u"style" ? FilmScore(FilmStyles::score(m_style)).rhythm() : FilmStyles::steadyRhythm(m_style);
        // media-finish: the user's music cuts the film on its beat (no clear beat: the style's steady rhythm).
        if (m_soundtrack == u"own" && m_ownRhythm)
            options.rhythm = *m_ownRhythm;
        m_plan = FilmPlan::memory(m_shots, options);
    }
    m_motions.clear();
    double time = 0;
    if (atFile) {
        for (const auto &segment : m_plan.segments()) {
            if (segment.kind == FilmSegment::Kind::Shot && m_plan.shots()[size_t(segment.index)].fileId == *atFile) {
                time = segment.start;
                break;
            }
        }
    }
    m_ended = false;
    Q_EMIT planChanged();
    Q_EMIT styleChanged();
    setTime(time);
    if (m_playing) {
        m_anchor = time;
        m_clock.restart();
    }
    Q_EMIT sought(time);
}

void FilmController::prepareMusic()
{
    const QUrl previous = m_musicSource;
    // media-finish: the user's own music, once its beat was looked for.
    if (m_soundtrack == u"own" && m_loaded && !m_plan.segments().empty() && !m_ownMusic.isEmpty()) {
        if (m_analysedMusic != m_ownMusic) {
            analyseOwnMusic();
            return;
        }
        m_musicSource = QUrl::fromLocalFile(m_ownMusic);
        m_musicLength = m_ownLength;
        Q_EMIT musicChanged();
        Q_EMIT sought(m_time);
        return;
    }
    if (m_soundtrack != u"style" || !m_loaded || m_plan.segments().empty()) {
        m_musicSource.clear();
        m_musicLength = 0;
        if (previous != m_musicSource)
            Q_EMIT musicChanged();
        return;
    }
    const FilmMood mood = FilmStyles::score(m_style);
    const double length = FilmScore(mood).length();
    // Made once (about a second) and cached.
    const auto generation = m_generation;
    QtConcurrent::run([mood] { return media::FilmScoreSynth::file(mood); }).then(this, [this, generation, length, mood](const QString &path) {
        if (generation != m_generation || m_soundtrack != u"style" || FilmStyles::score(m_style) != mood)
            return;
        m_musicSource = path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
        m_musicLength = length;
        Q_EMIT musicChanged();
        Q_EMIT sought(m_time);
    });
}

// MARK: Own music (media-finish)

QString FilmController::musicFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + u"/FilmMusic"_s;
}

bool FilmController::screenReaderActive()
{
    if (qEnvironmentVariableIsSet("NCP_SCREEN_READER"))
        return qEnvironmentVariableIntValue("NCP_SCREEN_READER") != 0;
#ifdef Q_OS_MACOS
    // VoiceOver itself: QAccessible::isActive() is also true for window managers and other assistive apps on the Mac.
    CFPreferencesAppSynchronize(CFSTR("com.apple.universalaccess"));
    Boolean valid = false;
    const Boolean value = CFPreferencesGetAppBooleanValue(CFSTR("voiceOverOnOffKey"), CFSTR("com.apple.universalaccess"), &valid);
    return valid && value;
#elif defined(Q_OS_WIN)
    // Narrator, NVDA, JAWS set the system's screen-reader flag.
    BOOL running = FALSE;
    if (SystemParametersInfoW(SPI_GETSCREENREADER, 0, &running, 0))
        return running;
    return false;
#else
    // Linux: Qt turns its AT-SPI bridge on only when the accessibility bus asks for it (Orca).
    return QAccessible::isActive();
#endif
}

void FilmController::chooseMusic(const QUrl &file)
{
    const QString source = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (source.isEmpty() || !QFileInfo::exists(source))
        return;
    const QString folder = musicFolder();
    const QString title = QFileInfo(source).completeBaseName();
    // A copy of its own (the user may move or delete the original), named by its content; off the GUI thread.
    QtConcurrent::run([source, folder]() -> QString {
        QFile in(source);
        if (!in.open(QIODevice::ReadOnly))
            return {};
        QCryptographicHash hash(QCryptographicHash::Sha256);
        hash.addData(&in);
        const QString suffix = QFileInfo(source).suffix().toLower();
        const QString target = folder + u'/' + QString::fromLatin1(hash.result().toHex().left(24)) +
                               (suffix.isEmpty() ? QString() : u'.' + suffix);
        QDir().mkpath(folder);
        if (!QFileInfo::exists(target) && !QFile::copy(source, target))
            return {};
        return target;
    }).then(this, [this, title, memory = m_memoryId](const QString &copy) {
        if (copy.isEmpty() || memory != m_memoryId) {
            if (copy.isEmpty())
                qCWarning(lcFilm) << "the music could not be copied";
            return;
        }
        m_ownMusic = copy;
        m_ownTitle = title;
        m_soundtrack = u"own"_s;
        saveChoice();
        Q_EMIT musicChanged();
        Q_EMIT styleChanged();
        prepareMusic();
    });
}

void FilmController::analyseOwnMusic()
{
    const QString file = m_ownMusic;
    m_analysing = true;
    Q_EMIT musicChanged();
    // The whole file for its length (at most ten minutes), the first minutes for the beat (Apple: AudioRhythm).
    QtConcurrent::run([file] {
        const auto pcm = media::FilmAudio::decode(file, int(BeatDetection::analysisSampleRate), 1, 600);
        std::pair<std::optional<FilmRhythm>, double> result{std::nullopt, pcm.seconds()};
        if (!pcm.isEmpty()) {
            const auto analysed = std::min<size_t>(pcm.samples.size(), size_t(BeatDetection::analysedSeconds * pcm.rate));
            result.first = BeatDetection::rhythm(std::vector<float>(pcm.samples.begin(), pcm.samples.begin() + qsizetype(analysed)), pcm.rate);
        }
        return result;
    }).then(this, [this, file](const std::pair<std::optional<FilmRhythm>, double> &result) {
        if (file != m_ownMusic)
            return;
        m_analysing = false;
        m_analysedMusic = file;
        m_ownRhythm = result.first;
        m_ownLength = result.second;
        qCInfo(lcFilm) << "own music:" << m_ownLength << "s," << (m_ownRhythm ? m_ownRhythm->tempo() : 0) << "bpm";
        if (m_ownLength <= 0) {
            // Not readable: the style's music instead.
            m_ownMusic.clear();
            m_ownTitle.clear();
            m_soundtrack = u"style"_s;
            m_problem.clear();
        }
        rebuild(true); // cut to the beat (or back to the style's rhythm)
        prepareMusic();
    });
}

// MARK: Choice

QString FilmController::choiceKey() const
{
    return (m_session ? m_session->accountId() : QString()) + u'/' + m_memoryId;
}

void FilmController::restoreChoice()
{
    QSettings settings;
    const QJsonObject all = QJsonDocument::fromJson(settings.value(u"films/choices"_s).toByteArray()).object();
    const QJsonObject choice = all.value(choiceKey()).toObject();
    m_style = FilmStyles::fromName(choice.value(u"style"_s).toString()).value_or(FilmStyles::standard);
    m_soundtrack = choice.value(u"soundtrack"_s).toString(u"style"_s);
    // media-finish: the memory's own music, when its copy is still there.
    m_ownMusic = choice.value(u"music"_s).toString();
    m_ownTitle = choice.value(u"musicTitle"_s).toString();
    if (!m_ownMusic.isEmpty() && !QFileInfo::exists(m_ownMusic)) {
        m_ownMusic.clear();
        m_ownTitle.clear();
    }
    if (m_soundtrack == u"own" && m_ownMusic.isEmpty())
        m_soundtrack = u"style"_s;
    Q_EMIT musicChanged();
    m_speed = settings.value(u"films/speed"_s, u"normal"_s).toString();
}

void FilmController::saveChoice()
{
    if (m_memoryId.isEmpty())
        return;
    QSettings settings;
    QJsonObject all = QJsonDocument::fromJson(settings.value(u"films/choices"_s).toByteArray()).object();
    QJsonObject entry{{u"style"_s, FilmStyles::name(m_style)},
                      {u"soundtrack"_s, m_soundtrack},
                      {u"at"_s, QDateTime::currentSecsSinceEpoch()}};
    if (!m_ownMusic.isEmpty()) { // media-finish
        entry.insert(u"music"_s, m_ownMusic);
        entry.insert(u"musicTitle"_s, m_ownTitle);
    }
    all.insert(choiceKey(), entry);
    // The last 300.
    while (all.size() > choiceLimit) {
        QString oldest;
        qint64 at = std::numeric_limits<qint64>::max();
        for (auto it = all.begin(); it != all.end(); ++it) {
            const qint64 when = it.value().toObject().value(u"at"_s).toInteger();
            if (when < at) {
                at = when;
                oldest = it.key();
            }
        }
        all.remove(oldest);
    }
    settings.setValue(u"films/choices"_s, QJsonDocument(all).toJson(QJsonDocument::Compact));
    // media-finish: copies of music no memory uses any more go.
    QSet<QString> used;
    for (auto it = all.begin(); it != all.end(); ++it)
        used.insert(it.value().toObject().value(u"music"_s).toString());
    const QDir folder(musicFolder());
    for (const auto &info : folder.entryInfoList(QDir::Files)) {
        if (!used.contains(info.filePath()))
            QFile::remove(info.filePath());
    }
}

QString FilmController::style() const
{
    return FilmStyles::name(m_style);
}

void FilmController::setStyle(const QString &name)
{
    const auto style = FilmStyles::fromName(name);
    if (!style || *style == m_style)
        return;
    m_style = *style;
    saveChoice();
    rebuild(true);
    prepareMusic();
}

void FilmController::setSoundtrack(const QString &soundtrack)
{
    const QString value = soundtrack == u"none"                          ? u"none"_s
                          : soundtrack == u"own" && !m_ownMusic.isEmpty() ? u"own"_s // media-finish
                                                                          : u"style"_s;
    if (value == m_soundtrack)
        return;
    m_soundtrack = value;
    saveChoice();
    rebuild(true);
    prepareMusic();
}

QVariantList FilmController::styles() const
{
    QVariantList result;
    for (const FilmStyle style : FilmStyles::all) {
        QString label;
        switch (style) {
        case FilmStyle::Cinematic: label = tr("Cinematic"); break;
        case FilmStyle::Upbeat: label = tr("Upbeat"); break;
        case FilmStyle::BlackAndWhite: label = tr("Black & White"); break;
        case FilmStyle::SuperEight: label = tr("Super 8"); break;
        case FilmStyle::Calm: label = tr("Calm"); break;
        }
        result.append(QVariantMap{{u"id"_s, FilmStyles::name(style)}, {u"label"_s, label}});
    }
    return result;
}

QVariantMap FilmController::look() const
{
    const FilmLook l = FilmStyles::look(m_style);
    return {{u"saturation"_s, l.saturation}, {u"contrast"_s, l.contrast}, {u"brightness"_s, l.brightness},
            {u"warmth"_s, l.warmth},         {u"fade"_s, l.fade},         {u"vignette"_s, l.vignette},
            {u"grain"_s, l.grain},           {u"jitter"_s, l.jitter},     {u"flicker"_s, l.flicker},
            {u"overscan"_s, l.overscan()},   {u"animated"_s, l.isAnimated()}};
}

double FilmController::zoom() const
{
    return FilmStyles::zoom(m_style);
}

QString FilmController::speed() const
{
    return m_speed;
}

void FilmController::setSpeed(const QString &speed)
{
    if (speed == m_speed)
        return;
    m_speed = speed;
    QSettings().setValue(u"films/speed"_s, speed);
    if (m_mode == u"throughTheYears")
        rebuild(false);
    else
        Q_EMIT planChanged();
}

QString FilmController::birthday() const
{
    if (m_person.isEmpty() || !m_session)
        return {};
    const QJsonObject all = QJsonDocument::fromJson(QSettings().value(u"films/birthdays/"_s + m_session->accountId()).toByteArray()).object();
    return all.value(m_person).toString();
}

void FilmController::setBirthday(const QString &birthday)
{
    if (m_person.isEmpty() || !m_session || birthday == this->birthday())
        return;
    QSettings settings;
    const QString key = u"films/birthdays/"_s + m_session->accountId();
    QJsonObject all = QJsonDocument::fromJson(settings.value(key).toByteArray()).object();
    if (QDate::fromString(birthday, Qt::ISODate).isValid())
        all.insert(m_person, birthday);
    else
        all.remove(m_person);
    settings.setValue(key, QJsonDocument(all).toJson(QJsonDocument::Compact));
    Q_EMIT planChanged();
}

void FilmController::setMuted(bool muted)
{
    if (m_muted == muted)
        return;
    m_muted = muted;
    Q_EMIT mutedChanged();
}

void FilmController::setReduceMotion(bool reduce)
{
    if (m_reduceMotion == reduce)
        return;
    m_reduceMotion = reduce;
    m_motions.clear();
    Q_EMIT reduceMotionChanged();
}

void FilmController::setViewportAspect(double aspect)
{
    if (!(aspect > 0) || std::abs(aspect - m_viewportAspect) < 1e-3)
        return;
    m_viewportAspect = aspect;
    m_motions.clear();
    Q_EMIT viewportChanged();
}

// MARK: Clock

void FilmController::play()
{
    if (m_plan.segments().empty() || m_playing)
        return;
    if (m_ended || m_time >= duration() - 0.05) {
        m_ended = false;
        setTime(0);
        Q_EMIT sought(0);
    }
    m_anchor = m_time;
    m_clock.restart();
    m_playing = true;
    Q_EMIT playingChanged();
}

void FilmController::pause()
{
    if (!m_playing)
        return;
    tick();
    stopClock();
}

void FilmController::stopClock()
{
    if (!m_playing)
        return;
    m_playing = false;
    Q_EMIT playingChanged();
}

void FilmController::togglePlaying()
{
    m_playing ? pause() : play();
}

void FilmController::seek(double time)
{
    const double clamped = std::clamp(time, 0.0, duration());
    m_ended = false;
    setTime(clamped);
    if (m_playing) {
        m_anchor = clamped;
        m_clock.restart();
    }
    Q_EMIT playingChanged();
    Q_EMIT sought(clamped);
}

void FilmController::next()
{
    if (const auto start = m_plan.nextStart(m_time))
        seek(*start);
}

void FilmController::previous()
{
    seek(m_plan.previousStart(m_time));
}

void FilmController::tick()
{
    if (!m_playing)
        return;
    const double now = m_anchor + double(m_clock.nsecsElapsed()) / 1e9;
    if (now >= duration()) {
        setTime(duration());
        m_ended = true;
        stopClock();
        return;
    }
    setTime(now);
}

void FilmController::setTime(double time)
{
    m_time = time;
    updateLayers();
    const int segment = m_plan.segmentIndex(time).value_or(0);
    if (segment != m_segment) {
        m_segment = segment;
        Q_EMIT segmentChanged();
    }
    Q_EMIT timeChanged();
}

void FilmController::updateLayers()
{
    m_layers.clear();
    for (const auto &layer : m_plan.layers(m_time)) {
        m_layers.append(QVariantMap{{u"segment"_s, layer.segment},
                                    {u"opacity"_s, layer.opacity},
                                    {u"progress"_s, layer.progress},
                                    {u"elapsed"_s, layer.elapsed}});
    }
}

// MARK: Segments

QVariantMap FilmController::segment(int index) const
{
    if (index < 0 || size_t(index) >= m_plan.segments().size())
        return {};
    const FilmSegment &s = m_plan.segments()[size_t(index)];
    QVariantMap result{{u"index"_s, index}, {u"start"_s, s.start}, {u"duration"_s, s.duration}, {u"transition"_s, s.transition}};
    switch (s.kind) {
    case FilmSegment::Kind::Title: result.insert(u"kind"_s, u"title"_s); break;
    case FilmSegment::Kind::Shot: result.insert(u"kind"_s, u"shot"_s); break;
    case FilmSegment::Kind::Flight:
        result.insert(u"kind"_s, u"flight"_s);
        result.insert(u"caption"_s, media::FilmFrameRenderer::flightCaption(s.fromName, s.toName));
        break;
    case FilmSegment::Kind::Card: result.insert(u"kind"_s, m_mode == u"throughTheYears" ? u"face"_s : u"card"_s); break;
    }
    if (const auto shotIndex = m_plan.shotIndex(s)) {
        const FilmShot &shot = m_plan.shots()[size_t(*shotIndex)];
        const FilmShotSource &source = m_sources[size_t(*shotIndex)];
        const QString edit = m_session ? m_session->pipeline()->renditionTag(source.fileId) : QString();
        result.insert(u"shot"_s, *shotIndex);
        result.insert(u"fileId"_s, source.fileId);
        result.insert(u"shotKind"_s, kindName(shot.kind));
        result.insert(u"clip"_s, shot.clip);
        result.insert(u"livePeer"_s, source.livePeer);
        result.insert(u"aspect"_s, shot.aspectRatio);
        result.insert(u"small"_s, previewUrl(source.fileId, source.etag, 1024, source.mimeType, {}, source.hasPreview, edit));
        result.insert(u"large"_s, previewUrl(source.fileId, source.etag, 4096, source.mimeType, {}, source.hasPreview, edit));
    }
    if (s.kind == FilmSegment::Kind::Card && m_mode == u"throughTheYears") {
        const int faceIndex = s.index == 0 ? 0 : s.index - 1;
        if (size_t(faceIndex) < m_faces.size()) {
            const auto &source = m_faces[size_t(faceIndex)];
            result.insert(u"fileId"_s, source.fileId);
            result.insert(u"isTitle"_s, s.index == 0);
            result.insert(u"large"_s, previewUrl(source.fileId, source.etag, 1024, source.mimeType, {}, source.hasPreview,
                                                   m_session ? m_session->pipeline()->renditionTag(source.fileId) : QString()));
        }
    }
    return result;
}

QVariantMap FilmController::camera(int index, double progress)
{
    if (index < 0 || size_t(index) >= m_plan.segments().size())
        return {};
    auto it = m_motions.find(index);
    if (it == m_motions.end()) {
        const FilmSegment &s = m_plan.segments()[size_t(index)];
        const auto shot = m_plan.shotIndex(s);
        const double aspect = shot ? m_plan.shots()[size_t(*shot)].aspectRatio : 4.0 / 3;
        const std::optional<FilmCrop> focus = shot && size_t(*shot) < m_focus.size() ? m_focus[size_t(*shot)] : std::nullopt;
        // Videos are not moved.
        const bool still = m_reduceMotion || (shot && m_plan.shots()[size_t(*shot)].isVideo());
        it = m_motions.insert(index, KenBurns::motion(aspect, m_viewportAspect, focus, s.seed, still, FilmStyles::zoom(m_style)));
    }
    QVariantMap result = rect(it->crop(progress));
    result.insert(u"fits"_s, it->fits);
    return result;
}

QVariantMap FilmController::flight(int index, double progress) const
{
    if (index < 0 || size_t(index) >= m_plan.segments().size())
        return {};
    const FilmSegment &s = m_plan.segments()[size_t(index)];
    if (s.kind != FilmSegment::Kind::Flight)
        return {};
    const auto region = MapFlight::region(s.from, s.to, m_viewportAspect);
    const FilmPoint from = MapFlight::place(s.from, region);
    const FilmPoint to = MapFlight::place(s.to, region);
    const double travelled = MapFlight::travelled(progress);
    QVariantList route;
    for (int step = 0; step <= 48; ++step) {
        const FilmPoint p = MapFlight::point(double(step) / 48 * travelled, from, to);
        route.append(QPointF(p.x, p.y));
    }
    const FilmPoint plane = MapFlight::point(travelled, from, to);
    return {{u"camera"_s, rect(MapFlight::camera(progress, from, to, m_reduceMotion))},
            {u"from"_s, QPointF(from.x, from.y)},
            {u"to"_s, QPointF(to.x, to.y)},
            {u"plane"_s, QPointF(plane.x, plane.y)},
            {u"route"_s, route}};
}

QVariantMap FilmController::lookAt(double time) const
{
    const FilmLook l = FilmStyles::look(m_style);
    const auto jitter = l.jitterOffset(time);
    const auto grain = l.grainOffset(time);
    return {{u"jitterX"_s, jitter.x}, {u"jitterY"_s, jitter.y}, {u"light"_s, l.light(time)}, {u"grainX"_s, grain.x}, {u"grainY"_s, grain.y}};
}

QString FilmController::timeText(double seconds) const
{
    const int total = int(std::floor(std::max(0.0, seconds)));
    return QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

QString FilmController::describe(int index) const
{
    if (index < 0 || size_t(index) >= m_plan.segments().size())
        return {};
    const FilmSegment &s = m_plan.segments()[size_t(index)];
    const CalendarContext calendar;
    switch (s.kind) {
    case FilmSegment::Kind::Title: return QStringList{m_title, m_subtitle, m_place}.filter(QRegularExpression(u"."_s)).join(u", "_s);
    case FilmSegment::Kind::Flight: return media::FilmFrameRenderer::flightCaption(s.fromName, s.toName);
    case FilmSegment::Kind::Card: {
        const QVariantMap info = face(s.index);
        return QStringList{m_title, info.value(u"caption"_s).toString(), info.value(u"age"_s).toString()}
            .filter(QRegularExpression(u"."_s))
            .join(u", "_s);
    }
    case FilmSegment::Kind::Shot: {
        const FilmShot &shot = m_plan.shots()[size_t(s.index)];
        const QString kind = shot.kind == FilmShot::Kind::Video ? tr("Video") : shot.kind == FilmShot::Kind::LivePhoto ? tr("Live Photo") : tr("Photo");
        return QStringList{kind, DateText::dayLabel(calendar.fromSeconds(shot.date), calendar), shot.place}
            .filter(QRegularExpression(u"."_s))
            .join(u", "_s);
    }
    }
    return {};
}

QVariantMap FilmController::face(int card) const
{
    // Card 0 is the title over the first face.
    const int index = card == 0 ? 0 : card - 1;
    if (index < 0 || size_t(index) >= m_faces.size())
        return {};
    const FilmShotSource &source = m_faces[size_t(index)];
    const double width = source.width;
    const double height = source.height;
    const auto eyes = ThroughTheYears::Eyes::estimated(source.face.value_or(FilmCrop{0.3, 0.3, 0.4, 0.4}), width, height);
    const auto transform = ThroughTheYears::alignment(eyes, 1, 1);
    const CalendarContext calendar;
    const QDateTime when = calendar.fromSeconds(source.date);
    // Month and year, or the year for yearly films.
    const auto period = m_faces.size() > 1 ? ThroughTheYears::period(
                                                 [&] {
                                                     std::vector<ThroughTheYears::Sample> samples;
                                                     for (const auto &f : m_faces)
                                                         samples.push_back({f.fileId, f.date, f.face});
                                                     return samples;
                                                 }(),
                                                 calendar)
                                           : ThroughTheYears::Period::Month;
    const QString caption = period == ThroughTheYears::Period::Year ? QString::number(when.date().year())
                                                                    : DateText::monthLabel(when, calendar);
    QString ageText;
    const QDate born = QDate::fromString(birthday(), Qt::ISODate);
    if (born.isValid()) {
        if (const auto age = ThroughTheYears::age(when, born, calendar)) {
            ageText = age->years ? tr("%n year(s) old", "", *age->years) : tr("%n month(s) old", "", age->months.value_or(0));
        }
    }
    return {{u"a"_s, transform.a},           {u"b"_s, transform.b},       {u"tx"_s, transform.tx},
            {u"ty"_s, transform.ty},         {u"width"_s, width},         {u"height"_s, height},
            {u"caption"_s, caption},         {u"age"_s, ageText},         {u"fileId"_s, source.fileId}};
}

} // namespace ncp::ui
