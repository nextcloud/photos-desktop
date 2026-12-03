// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Renders a memory film's frames into images (SPEC-2026-11-27 §7.1 → Apple §15.1 MF-2): the same plan, camera moves,
// title card, map flights and look as the player, composited with QPainter so the video export is deterministic and
// runs on a worker thread. Pictures are graded once with the style's colour matrix when they are loaded; vignette,
// grain, flicker and the jittering gate are drawn over every frame. Ported in spirit from photos-apple:
// PhotosMedia/FilmExporter.swift, PhotosMedia/FilmLookFilter.swift.

#pragma once

#include "domain/FilmPlan.h"
#include "domain/FilmStyle.h"

#include <QFont>
#include <QHash>
#include <QImage>
#include <QSize>
#include <QString>

#include <functional>
#include <optional>
#include <vector>

namespace ncp::media {

/// The serif family the film's titles are set in (New York / Georgia / Noto Serif / DejaVu Serif …, else the system's
/// serif).
QString filmSerifFamily();

class FilmFrameRenderer
{
public:
    struct Input
    {
        domain::FilmPlan plan;
        QSize size{1920, 1080};
        domain::FilmLook look;
        /// Reduce Motion: no camera moves, the map does not fly.
        bool still = false;
        double zoom = 1.15;
        QString title;
        QString subtitle;
        QString place;
        /// A shot's picture (any size; null when it could not be loaded). Called on the rendering thread.
        std::function<QImage(int shot)> picture;
        /// A clip's frame `elapsed` seconds in (videos, Live Photo motion), null when there is none.
        std::function<QImage(int shot, double elapsed)> clipFrame;
        /// A prepared card (year in review, through the years), drawn whole.
        std::function<QImage(int card)> card;
        /// Where the camera should look in each shot (faces), when known.
        std::vector<std::optional<domain::FilmCrop>> focus;
    };

    explicit FilmFrameRenderer(Input input);

    QSize size() const { return m_input.size; }
    double duration() const { return m_input.plan.duration(); }
    /// The frame at `time` (seconds).
    QImage render(double time);

    /// Applies a look's colour matrix to an image (for pictures and clip frames; titles are not graded).
    static QImage graded(const QImage &image, const domain::FilmLook &look);
    /// A tiny copy drawn enlarged: a blur for free, behind pictures shown whole.
    static QImage blurred(const QImage &image, int width = 48);
    /// "Lisbon to Porto" under a map flight.
    static QString flightCaption(const QString &from, const QString &to);

private:
    struct Picture
    {
        QImage graded;
        QImage fill;
    };
    const Picture &picture(int shot);
    void drawLayer(QPainter &painter, const domain::FilmLayer &layer, double time);
    void drawShot(QPainter &painter, int shot, int segment, const domain::FilmLayer &layer, bool showsClip);
    void drawFlight(QPainter &painter, const domain::FilmSegment &segment, const domain::FilmLayer &layer);
    void drawTitle(QPainter &painter);
    void drawCaption(QPainter &painter, const QString &text);
    void drawLook(QPainter &painter, double time);
    domain::KenBurns::Motion motion(int segment, int shot);
    const QImage &titleOverlay();
    const QImage &vignette();
    const QImage &grainTile();

    Input m_input;
    QHash<int, Picture> m_pictures;
    QHash<int, domain::KenBurns::Motion> m_motions;
    QHash<int, QImage> m_maps;
    QImage m_titleOverlay;
    QImage m_vignette;
    QImage m_grain;
    QImage m_layer;
};

} // namespace ncp::media
