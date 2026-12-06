// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Geotag from GPS Track… (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.3): one or more GPX/KML files make a track; the
// selection's photos (or, without a selection, the library's photos taken within 14 hours of the track) get the
// position at their capture time, with the camera clock offset (±14 h; the best one suggested), the tolerance and the
// longest gap to interpolate over. The preview shows the track and each match before anything changes; by default only
// photos without a location are tagged. Positions are written through the outbox's metadata operation (core-finish),
// with Undo.

#pragma once

#include "core/Session.h"
#include "domain/GpxTrack.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariantList>

namespace ncp::ui {

class GpxGeotagModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// The photos to tag; empty: the library around the track.
    Q_PROPERTY(QVariantList fileIds READ fileIds WRITE setFileIds NOTIFY scopeChanged)
    Q_PROPERTY(bool available READ available NOTIFY sessionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY trackChanged)
    Q_PROPERTY(QString error READ error NOTIFY trackChanged)
    Q_PROPERTY(QStringList files READ files NOTIFY trackChanged)
    Q_PROPERTY(QString trackName READ trackName NOTIFY trackChanged)
    Q_PROPERTY(int pointCount READ pointCount NOTIFY trackChanged)
    Q_PROPERTY(double trackStart READ trackStart NOTIFY trackChanged)
    Q_PROPERTY(double trackEnd READ trackEnd NOTIFY trackChanged)
    /// [[latitude, longitude], …], thinned for drawing.
    Q_PROPERTY(QVariantList trackPath READ trackPath NOTIFY trackChanged)
    /// [minLat, minLon, maxLat, maxLon] of the track.
    Q_PROPERTY(QVariantList bounds READ bounds NOTIFY trackChanged)
    Q_PROPERTY(int offsetMinutes READ offsetMinutes WRITE setOffsetMinutes NOTIFY settingsChanged)
    Q_PROPERTY(int toleranceMinutes READ toleranceMinutes WRITE setToleranceMinutes NOTIFY settingsChanged)
    Q_PROPERTY(int maxGapMinutes READ maxGapMinutes WRITE setMaxGapMinutes NOTIFY settingsChanged)
    Q_PROPERTY(bool onlyWithoutLocation READ onlyWithoutLocation WRITE setOnlyWithoutLocation NOTIFY settingsChanged)
    /// [{fileId, name, time, latitude, longitude, minutes, interpolated, hadLocation}]
    Q_PROPERTY(QVariantList matches READ matches NOTIFY matchesChanged)
    /// Photos looked at (the scope, after "only without a location").
    Q_PROPERTY(int candidateCount READ candidateCount NOTIFY matchesChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)

public:
    explicit GpxGeotagModel(QObject *parent = nullptr);
    QVariantList fileIds() const { return m_fileIds; }
    void setFileIds(const QVariantList &ids);
    bool available() const;
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QStringList files() const { return m_files; }
    QString trackName() const { return m_track.name; }
    int pointCount() const { return int(m_track.points.size()); }
    double trackStart() const { return m_track.start(); }
    double trackEnd() const { return m_track.end(); }
    QVariantList trackPath() const { return m_path; }
    QVariantList bounds() const { return m_bounds; }
    int offsetMinutes() const { return m_offsetMinutes; }
    void setOffsetMinutes(int minutes);
    int toleranceMinutes() const { return m_toleranceMinutes; }
    void setToleranceMinutes(int minutes);
    int maxGapMinutes() const { return m_maxGapMinutes; }
    void setMaxGapMinutes(int minutes);
    bool onlyWithoutLocation() const { return m_onlyWithoutLocation; }
    void setOnlyWithoutLocation(bool value);
    QVariantList matches() const { return m_matches; }
    int candidateCount() const { return m_candidateCount; }
    bool canUndo() const { return !m_undo.isEmpty(); }

    /// Reads GPX/KML files (paths or `file:` URLs) in the background and adds them to the track.
    Q_INVOKABLE void load(const QVariantList &pathsOrUrls);
    Q_INVOKABLE void clear();
    /// Sets the offset that places the most photos (or agrees with the located ones); false when none does.
    Q_INVOKABLE bool suggestOffset();
    /// Writes the matched positions; returns how many photos get one.
    Q_INVOKABLE int apply();
    Q_INVOKABLE void undo();

Q_SIGNALS:
    void sessionChanged();
    void scopeChanged();
    void trackChanged();
    void settingsChanged();
    void matchesChanged();
    void undoChanged();
    void changed(const QString &message);

private:
    void reloadPhotos();
    void rematch();
    QList<domain::GpxTagger::Photo> taggerPhotos(bool all) const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QVariantList m_fileIds;
    bool m_loading = false;
    QString m_error;
    QStringList m_files;
    domain::GpxTrack m_track;
    QVariantList m_path;
    QVariantList m_bounds;
    int m_offsetMinutes = 0;
    int m_toleranceMinutes = 5;
    int m_maxGapMinutes = 15;
    bool m_onlyWithoutLocation = true;
    std::vector<MediaItem> m_photos;
    QList<domain::GpxTagger::Match> m_found;
    QVariantList m_matches;
    int m_candidateCount = 0;
    struct Previous
    {
        FileId fileId;
        std::optional<double> latitude, longitude;
    };
    QList<Previous> m_undo;
};

} // namespace ncp::ui
