// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The memory film player's model (SPEC-2026-11-27 §7.1 → Apple §15.1 MF-1, §16.6): loads a memory's pictures from the
// index, builds the film's plan in the chosen style and music, runs the clock, and tells the Qt Quick player what is on
// screen (the layers, each segment's picture or clip, the camera's window, the map flight, the look). The style and
// music are remembered per memory on this computer (last 300). Also plays "Through the years" (FS-1) as a time-lapse of
// faces. Ported in spirit from photos-apple: PhotosAppUI/Discover/MemoryFilmModel.swift, FilmStyles.swift,
// MemoryMusic.swift.

#pragma once

#include "core/Session.h"
#include "domain/FilmPlan.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QRectF>
#include <QUrl>
#include <QVariant>

namespace ncp::ui {

/// What a film needs to know about a shot beyond the plan (for its picture, clip and caption).
struct FilmShotSource
{
    qint64 fileId = 0;
    QString etag;
    QString mimeType;
    QString name;
    bool hasPreview = true;
    qint64 livePeer = 0;
    int width = 0;
    int height = 0;
    double date = 0;
    QString place;
    /// Through the years: the person's face box (0…1).
    std::optional<domain::FilmCrop> face;
};

class FilmController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// "memory" or "throughTheYears".
    Q_PROPERTY(QString mode READ mode NOTIFY planChanged)
    Q_PROPERTY(QString title READ title NOTIFY planChanged)
    Q_PROPERTY(QString subtitle READ subtitle NOTIFY planChanged)
    Q_PROPERTY(QString place READ place NOTIFY planChanged)
    Q_PROPERTY(QString memoryId READ memoryId NOTIFY planChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY planChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY planChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY planChanged)
    Q_PROPERTY(int segmentCount READ segmentCount NOTIFY planChanged)
    Q_PROPERTY(int shotCount READ shotCount NOTIFY planChanged)
    Q_PROPERTY(double duration READ duration NOTIFY planChanged)
    Q_PROPERTY(double time READ time NOTIFY timeChanged)
    Q_PROPERTY(QVariantList layers READ layers NOTIFY timeChanged)
    Q_PROPERTY(double brightness READ brightness NOTIFY timeChanged)
    Q_PROPERTY(int currentSegment READ currentSegment NOTIFY segmentChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool ended READ ended NOTIFY playingChanged)
    Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY styleChanged)
    /// "style" (the style's own score), "own" (the user's music, media-finish) or "none" (the videos' own sound).
    Q_PROPERTY(QString soundtrack READ soundtrack WRITE setSoundtrack NOTIFY styleChanged)
    /// media-finish: the user's own music for this memory (a copy in the app's data folder) and its name.
    Q_PROPERTY(bool hasOwnMusic READ hasOwnMusic NOTIFY musicChanged)
    Q_PROPERTY(QString ownMusicTitle READ ownMusicTitle NOTIFY musicChanged)
    /// The own music is being read (its beat is looked for).
    Q_PROPERTY(bool analysingMusic READ analysingMusic NOTIFY musicChanged)
    /// The film is cut to the own music's beat (false: no clear beat, the style's steady rhythm).
    Q_PROPERTY(bool cutToBeat READ cutToBeat NOTIFY musicChanged)
    Q_PROPERTY(QVariantList styles READ styles CONSTANT)
    Q_PROPERTY(QVariantMap look READ look NOTIFY styleChanged)
    Q_PROPERTY(double zoom READ zoom NOTIFY styleChanged)
    Q_PROPERTY(QUrl musicSource READ musicSource NOTIFY musicChanged)
    Q_PROPERTY(double musicLength READ musicLength NOTIFY musicChanged)
    Q_PROPERTY(bool hasMusic READ hasMusic NOTIFY musicChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    /// Reduce Motion (the system's setting, or chosen in the player): no camera moves, the map does not fly.
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY reduceMotionChanged)
    Q_PROPERTY(double viewportAspect READ viewportAspect WRITE setViewportAspect NOTIFY viewportChanged)
    Q_PROPERTY(QString serifFamily READ serifFamily CONSTANT)
    /// Through the years: the speed ("slow", "normal", "fast") and the person's birthday (ISO date, may be empty).
    Q_PROPERTY(QString speed READ speed WRITE setSpeed NOTIFY planChanged)
    Q_PROPERTY(QString birthday READ birthday WRITE setBirthday NOTIFY planChanged)

public:
    explicit FilmController(QObject *parent = nullptr);

    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    QString mode() const { return m_mode; }
    QString title() const { return m_title; }
    QString subtitle() const { return m_subtitle; }
    QString place() const { return m_place; }
    QString memoryId() const { return m_memoryId; }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded; }
    QString problem() const { return m_problem; }
    int segmentCount() const { return int(m_plan.segments().size()); }
    int shotCount() const { return int(m_plan.shots().size()); }
    double duration() const { return m_plan.duration(); }
    double time() const { return m_time; }
    QVariantList layers() const { return m_layers; }
    double brightness() const { return m_plan.brightness(m_time); }
    int currentSegment() const { return m_segment; }
    bool playing() const { return m_playing; }
    bool ended() const { return m_ended; }
    QString style() const;
    void setStyle(const QString &style);
    QString soundtrack() const { return m_soundtrack; }
    void setSoundtrack(const QString &soundtrack);
    QVariantList styles() const;
    QVariantMap look() const;
    double zoom() const;
    QUrl musicSource() const { return m_musicSource; }
    double musicLength() const { return m_musicLength; }
    bool hasMusic() const { return !m_musicSource.isEmpty(); }
    bool muted() const { return m_muted; }
    // media-finish
    bool hasOwnMusic() const { return !m_ownMusic.isEmpty(); }
    QString ownMusicTitle() const { return m_ownTitle; }
    QString ownMusicFile() const { return m_ownMusic; }
    bool analysingMusic() const { return m_analysing; }
    bool cutToBeat() const { return m_soundtrack == u"own" && m_ownRhythm.has_value(); }
    void setMuted(bool muted);
    bool reduceMotion() const { return m_reduceMotion; }
    void setReduceMotion(bool reduce);
    double viewportAspect() const { return m_viewportAspect; }
    void setViewportAspect(double aspect);
    QString serifFamily() const;
    QString speed() const;
    void setSpeed(const QString &speed);
    QString birthday() const;
    void setBirthday(const QString &birthday);

    const domain::FilmPlan &plan() const { return m_plan; }
    const std::vector<FilmShotSource> &sources() const { return m_sources; }
    /// The focus (faces) of each shot, for the camera.
    const std::vector<std::optional<domain::FilmCrop>> &focus() const { return m_focus; }
    domain::FilmStyle filmStyle() const { return m_style; }

    /// A memory as the memory models describe it: memoryId, title, subtitle, kind, fileIds, cover.
    Q_INVOKABLE void loadMemory(const QVariantMap &memory);
    /// media-finish: "Choose Music…": a local audio file becomes this memory's music (copied into the app's data
    /// folder), the film is cut to its beat when it has a clear one.
    Q_INVOKABLE void chooseMusic(const QUrl &file);
    /// media-finish: a screen reader is running (the film then starts paused, as the Apple app with VoiceOver): VoiceOver
    /// on the Mac, the system's screen-reader flag on Windows (Narrator, NVDA, JAWS), Qt's AT-SPI bridge on Linux (Orca).
    /// `NCP_SCREEN_READER=1`/`0` overrides it for testing.
    Q_INVOKABLE static bool screenReaderActive();
    /// A time-lapse of a named person's face (Recognize).
    Q_INVOKABLE void loadThroughTheYears(const QString &person);

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void togglePlaying();
    Q_INVOKABLE void seek(double time);
    Q_INVOKABLE void next();
    Q_INVOKABLE void previous();
    /// Called by the player for every frame it draws: moves the clock on.
    Q_INVOKABLE void tick();

    /// What a segment shows: kind ("title", "shot", "flight", "card"), the shot's picture (fileId, etag, mime, kind
    /// "photo"/"video"/"live", livePeer, clip, aspect), start, duration, transition, the flight's caption.
    Q_INVOKABLE QVariantMap segment(int index) const;
    /// The camera's window onto a segment's picture at `progress` (picture coordinates; may reach outside it) and
    /// whether the picture is shown whole over a blurred copy.
    Q_INVOKABLE QVariantMap camera(int index, double progress);
    /// A map flight at `progress`: the camera's window onto the map picture, the stops and the route so far (map
    /// picture coordinates 0…1).
    Q_INVOKABLE QVariantMap flight(int index, double progress) const;
    /// The look at `time`: the gate's offset (share of the height), the light (1 unchanged) and the grain's offset.
    Q_INVOKABLE QVariantMap lookAt(double time) const;
    /// "1:05".
    Q_INVOKABLE QString timeText(double seconds) const;
    /// Spoken description of a segment (title, place caption, or the photo's kind, date and place).
    Q_INVOKABLE QString describe(int index) const;
    /// Through the years: the transform that lines up a face's eyes in a square frame of side 1 (photo pixels → frame),
    /// as {a, b, tx, ty}, with the photo's pixel size; the caption (month and year, the age).
    Q_INVOKABLE QVariantMap face(int card) const;

    /// The system's Reduce Motion / "animations off" setting.
    static bool systemReducesMotion();

Q_SIGNALS:
    void sessionChanged();
    void planChanged();
    void timeChanged();
    void segmentChanged();
    void playingChanged();
    void styleChanged();
    void musicChanged();
    void mutedChanged();
    void reduceMotionChanged();
    void viewportChanged();
    /// The film jumped (seek, next, previous, rebuild): the music and clips follow.
    void sought(double time);

private:
    void rebuild(bool keepPlace);
    void updateLayers();
    void setTime(double time);
    void prepareMusic();
    void analyseOwnMusic(); // media-finish
    static QString musicFolder(); // media-finish
    void saveChoice();
    void restoreChoice();
    void stopClock();
    QString choiceKey() const;

    QPointer<core::Session> m_session;
    QString m_mode = QStringLiteral("memory");
    QString m_memoryId;
    QString m_title;
    QString m_subtitle;
    QString m_place;
    QString m_kind;
    QString m_person;
    qint64 m_coverId = 0;
    bool m_loading = false;
    bool m_loaded = false;
    QString m_problem;
    std::vector<domain::FilmShot> m_shots;
    std::vector<FilmShotSource> m_sources;
    std::vector<std::optional<domain::FilmCrop>> m_focus;
    /// Through the years: the faces in their order (card i + 1).
    std::vector<FilmShotSource> m_faces;
    domain::FilmPlan m_plan;
    domain::FilmStyle m_style = domain::FilmStyle::Cinematic;
    QString m_soundtrack = QStringLiteral("style");
    QString m_speed = QStringLiteral("normal");
    QHash<int, domain::KenBurns::Motion> m_motions;
    QVariantList m_layers;
    QUrl m_musicSource;
    double m_musicLength = 0;
    // media-finish: own music.
    QString m_ownMusic;
    QString m_ownTitle;
    QString m_analysedMusic;
    std::optional<domain::FilmRhythm> m_ownRhythm;
    double m_ownLength = 0;
    bool m_analysing = false;
    double m_time = 0;
    double m_anchor = 0;
    QElapsedTimer m_clock;
    int m_segment = 0;
    bool m_playing = false;
    bool m_ended = false;
    bool m_muted = false;
    bool m_reduceMotion = false;
    double m_viewportAspect = 16.0 / 9;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
