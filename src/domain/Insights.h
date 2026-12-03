// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Insights (SPEC-2026-11-27 §7.1 row §16.5; Apple §16.5.1): what the library's EXIF says about how its photos were
// taken — cameras, lenses, focal lengths, apertures, ISO, shutter speeds, time of day, keeper rate by lens. Parsing the
// server's EXIF tags, the photographer's scales, the filters behind the bars, and the summary. Pure.
// Ported from photos-apple: PhotosDomain/PhotoInsights.swift.

#pragma once

#include "domain/Culling.h"

#include <QHash>
#include <QList>
#include <QString>

#include <optional>
#include <vector>

namespace ncp::domain {

/// What Insights knows of a photo's capture.
struct ExifFacts
{
    /// "Nikon D700", "iPhone 14 Pro".
    std::optional<QString> camera;
    /// create-finish: the maker and model as the camera wrote them ("NIKON CORPORATION", "NIKON D700"), for smart
    /// album rules (which match them as the Apple app does).
    std::optional<QString> make;
    std::optional<QString> model;
    std::optional<QString> lens;
    /// The real focal length in millimetres.
    std::optional<double> focalLength;
    /// The 35 mm equivalent, when the camera wrote it.
    std::optional<double> focalLength35;
    /// The f-number (2.8 for ƒ/2.8).
    std::optional<double> aperture;
    std::optional<int> iso;
    /// Exposure time in seconds.
    std::optional<double> exposure;
    /// The hour on the camera's clock (0–23).
    std::optional<int> hour;

    /// The 35 mm equivalent where the camera wrote one, else the real focal length.
    std::optional<double> chartFocalLength() const { return focalLength35 ? focalLength35 : focalLength; }
    bool hasCameraData() const;
    bool isEmpty() const;
    bool operator==(const ExifFacts &) const = default;

    /// The facts in a server's EXIF tags (`nc:metadata-photos-exif` and `-ifd0` merged into one map). Values come as
    /// rationals ("28/10"), numbers or text; what makes no sense (0, negative, absurd) is left out.
    static ExifFacts parse(const QHash<QString, QString> &tags);
    /// `"28/10"` → 2.8, `"100"` → 100; nothing for "0/0" and text.
    static std::optional<double> number(const QString &raw);
    /// "Nikon D700" from "NIKON CORPORATION" / "NIKON D700"; "iPhone 14 Pro" from "Apple" / "iPhone 14 Pro".
    static std::optional<QString> cameraName(const QString &make, const QString &model);
    /// A lens name, nothing for the placeholders some cameras write ("----", "0", "Unknown").
    static std::optional<QString> lensName(const QString &raw);
    /// The hour of `"2024:06:14 09:12:30"` (EXIF's local time without zone).
    static std::optional<int> hourOfExifDate(const QString &raw);
};

/// The steps a photographer thinks in; a value belongs to the nearest step on a logarithmic scale.
class StopScale
{
public:
    explicit StopScale(std::vector<double> stops);
    const std::vector<double> &stops() const { return m_stops; }
    double stop(double value) const;
    int index(double value) const;
    /// [lower, upper): from the geometric middle to the step below to the one to the step above.
    std::pair<double, double> range(double stop) const;

    static const StopScale &focalLength();
    static const StopScale &aperture();
    static const StopScale &iso();
    static const StopScale &shutter();

private:
    std::vector<double> m_stops;
};

/// What a click on a bar opens.
struct InsightsFilter
{
    enum class Kind { Camera, Lens, FocalLength, Aperture, Iso, Shutter, Hour, Keepers };
    Kind kind = Kind::Camera;
    QString name;
    /// Keepers: the camera of photos without a lens name.
    QString camera;
    double stop = 0;
    int hour = 0;

    bool matches(const ExifFacts &facts, const CullMark &mark = {}) const;
    /// "camera:Nikon D700", "focal:35", "hour:9", "keepers:<lens>|<camera>" (QML passes these).
    static std::optional<InsightsFilter> fromString(const QString &text);
    QString toString() const;
};

struct InsightsBar
{
    QString key;
    double stop = 0;
    int count = 0;
};

struct KeeperRate
{
    QString lens;
    QString camera;
    int total = 0;
    int keepers = 0;
    double rate() const { return total == 0 ? 0 : double(keepers) / total; }
};

struct InsightsRow
{
    ExifFacts facts;
    CullMark mark;
};

struct InsightsSummary
{
    int analysed = 0;
    int withCameraData = 0;
    int reviewed = 0;
    int keepers = 0;
    /// Most used first.
    std::vector<InsightsBar> cameras, lenses;
    /// In the order of the scale.
    std::vector<InsightsBar> focalLengths, apertures, isos, shutterSpeeds;
    std::vector<int> hours = std::vector<int>(24, 0);
    /// Best rate first; only lenses with `minimumForRate` photos, and only once something was rated.
    std::vector<KeeperRate> keeperRates;
};

namespace PhotoInsights {
/// Picked, or three stars or more without being rejected.
bool isKeeper(const CullMark &mark);
inline constexpr int minimumForRate = 5;
InsightsSummary summarize(const std::vector<InsightsRow> &rows);
/// "35 mm", "ƒ/2.8", "ISO 400", "1/250 s", "2 s".
QString focalText(double stop);
QString apertureText(double stop);
QString isoText(double stop);
QString shutterText(double seconds);
/// "35 mm ƒ/2.8 1/250 s ISO 400" (the loupe's exposure line); empty without data.
QString exposureLine(const ExifFacts &facts);
} // namespace PhotoInsights

} // namespace ncp::domain
