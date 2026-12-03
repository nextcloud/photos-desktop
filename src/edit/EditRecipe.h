// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Non-destructive edit recipes (SPEC §7.15, docs/reference/apple-app/EDIT-FORMAT.md §3): what the editor did to a
// photo, as a small versioned JSON document stored in the user's own files (`/.nextcloud-photos/edits/<fileId>.json`).
// Versions 1 and 2 are read and written; keys this version does not know are kept when a recipe is rewritten. Ported
// from photos-apple: PhotosMedia/Editing/EditRecipe.swift, PhotoEditing.swift (PhotoEdits), CropRect.swift,
// ToneCurve.swift, ColorMixer.swift, EditMasks.swift (MaskAdjustment), InpaintingRecipe.swift.

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QSizeF>
#include <QString>

#include <array>
#include <optional>
#include <vector>

namespace ncp::edit {

/// A crop as fractions of the straightened, turned and mirrored picture, origin top left (EDIT-FORMAT §3.2).
struct CropRect
{
    double x = 0;
    double y = 0;
    double width = 1;
    double height = 1;

    static constexpr double minimumSide = 0.05;

    double maxX() const { return x + width; }
    double maxY() const { return y + height; }
    bool isFull() const;
    bool operator==(const CropRect &) const = default;

    CropRect rotatedClockwise() const { return {1 - maxY(), x, height, width}; }
    CropRect rotatedCounterclockwise() const { return {y, 1 - maxX(), height, width}; }
    CropRect flippedHorizontally() const { return {1 - maxX(), y, width, height}; }
    /// Width over height in pixels on a picture of `size`.
    double pixelAspect(QSizeF size) const;
    /// Whole pixels of a picture of `width` × `height` (top-left origin), as the Apple app rounds them.
    void pixelRect(int width, int height, int *left, int *top, int *right, int *bottom) const;

    /// The largest area with `aspect` (pixel width over height) in the middle of a picture of `size`.
    static CropRect centered(double aspect, QSizeF size);
    /// Kept inside the picture and never smaller than the crop tool allows; nothing when not finite or full.
    static std::optional<CropRect> sanitized(CropRect crop);

    enum class Handle { TopLeft, Top, TopRight, Right, BottomRight, Bottom, BottomLeft, Left, Move };
    /// The area after `handle` was dragged by `dx`, `dy` (fractions); `lockedAspect` keeps a pixel aspect.
    CropRect dragged(Handle handle, double dx, double dy, std::optional<double> lockedAspect, QSizeF size) const;

private:
    CropRect resized(Handle handle, double dx, double dy, double ratio) const;
};

enum class Aspect { Free, Original, Square, FourThree, SixteenNine, ThreeTwo };
QString aspectName(Aspect aspect);
std::optional<Aspect> aspectFromName(const QString &name);
/// The pixel aspect (width over height) of a preset on a picture of `size`; nothing for a free crop.
std::optional<double> aspectRatio(Aspect aspect, QSizeF size);

enum class Filter { None, Vivid, VividWarm, VividCool, Dramatic, Mono, Silvertone, Noir };
QString filterName(Filter filter);
std::optional<Filter> filterFromName(const QString &name);
inline constexpr std::array allFilters{Filter::None,   Filter::Vivid, Filter::VividWarm,  Filter::VividCool,
                                       Filter::Dramatic, Filter::Mono, Filter::Silvertone, Filter::Noir};

// MARK: Curves (EDIT-FORMAT §4.4)

struct CurvePoint
{
    double x = 0;
    double y = 0;
    bool operator==(const CurvePoint &) const = default;
};

/// A tone curve: control points joined by a monotone cubic spline (Fritsch–Carlson).
class ToneCurve
{
public:
    static constexpr int maximumPoints = 16;
    static constexpr double minimumGap = 0.01;

    ToneCurve();
    /// Sorted, clamped to 0…1, points closer than `minimumGap` merged (the later wins), at most 16 (the first 15 and
    /// the last); fewer than two points give the straight line.
    explicit ToneCurve(std::vector<CurvePoint> points);

    const std::vector<CurvePoint> &points() const { return m_points; }
    bool isIdentity() const;
    bool operator==(const ToneCurve &) const = default;

    ToneCurve adding(CurvePoint point) const;
    ToneCurve removing(int index) const;
    ToneCurve moving(int index, CurvePoint point) const;

    std::vector<double> tangents() const;
    double value(double x) const;
    /// The curve sampled at `count` evenly spaced inputs from 0 to 1.
    std::vector<double> table(int count) const;

private:
    std::vector<CurvePoint> m_points;
};

struct ToneCurves
{
    enum Channel { Rgb, Red, Green, Blue };
    std::array<ToneCurve, 4> channels;

    bool isIdentity() const;
    bool operator==(const ToneCurves &) const = default;
    ToneCurve &operator[](int channel) { return channels[size_t(channel)]; }
    const ToneCurve &operator[](int channel) const { return channels[size_t(channel)]; }
    static QString channelName(int channel);

    static constexpr int tableSize = 1024;
    /// For each of 1024 input levels the red, green and blue output (`out = red(rgb(in))`), as the Apple app's table.
    std::vector<float> table() const;
};

// MARK: Colour mixer (EDIT-FORMAT §4.5)

struct MixerAdjustment
{
    double hue = 0;
    double saturation = 0;
    double luminance = 0;
    bool isIdentity() const { return hue == 0 && saturation == 0 && luminance == 0; }
    bool operator==(const MixerAdjustment &) const = default;
};

struct ColorMixer
{
    enum Band { Red, Orange, Yellow, Green, Aqua, Blue, Purple, Magenta, BandCount };
    std::array<MixerAdjustment, BandCount> bands;

    static constexpr double maximumHueShift = 30;
    static constexpr int cubeSize = 32;
    static double bandHue(int band);
    static QString bandName(int band);

    bool isIdentity() const;
    bool operator==(const ColorMixer &) const = default;
    MixerAdjustment &operator[](int band) { return bands[size_t(band)]; }
    const MixerAdjustment &operator[](int band) const { return bands[size_t(band)]; }

    /// The two ranges a hue (degrees) belongs to, with weights adding up to 1.
    static std::array<std::pair<int, double>, 2> weights(double hue);
    /// One sRGB colour (0…1) through the mixer.
    std::array<double, 3> map(double red, double green, double blue) const;
    static std::array<double, 3> hsl(double r, double g, double b);
    static std::array<double, 3> rgb(double hue, double saturation, double lightness);
    /// The 32³ lookup table (RGB floats, red fastest), as `CIColorCubeWithColorSpace` reads it.
    std::vector<float> cube() const;
};

// MARK: Adjustments

/// The adjustment sliders; masks use the first ten (EDIT-FORMAT §3.2).
struct Adjustments
{
    double exposure = 0;
    double brightness = 0;
    double contrast = 1;
    double highlights = 1;
    double shadows = 0;
    double saturation = 1;
    double vibrance = 0;
    double warmth = 0;
    double tint = 0;
    double sharpness = 0;
    double vignette = 0;
    double noiseReduction = 0;
    double colorNoiseReduction = 0;

    bool operator==(const Adjustments &) const = default;

    struct Spec
    {
        const char16_t *name;
        double Adjustments::*member;
        double neutral;
        double minimum;
        double maximum;
        /// Masks have this adjustment too.
        bool inMasks;
        /// Needs format version 2.
        bool version2;
    };
    static const std::vector<Spec> &specs();
    static const Spec *spec(const QString &name);
    /// Every value at its "unchanged" value (all of them, or only those masks have).
    bool isIdentity(bool masksOnly = false) const;
    double value(const QString &name) const;
    void setValue(const QString &name, double value);
};

enum class MaskTarget { Subject, Background, Sky, People };
QString maskTargetName(MaskTarget target);
std::optional<MaskTarget> maskTargetFromName(const QString &name);

struct MaskAdjustment
{
    MaskTarget target = MaskTarget::Subject;
    bool inverted = false;
    Adjustments adjustments;
    /// The JSON the mask was read from: keys of other apps (in the mask and in its adjustments) stay on rewrite
    /// (EDIT-FORMAT §7.4). Not part of what the mask renders, so not compared.
    QJsonObject source;
    bool isIdentity() const { return adjustments.isIdentity(true); }
    bool operator==(const MaskAdjustment &other) const
    {
        return target == other.target && inverted == other.inverted && adjustments == other.adjustments;
    }
};

// MARK: Removed objects (EDIT-FORMAT §4.9)

struct RetouchStroke
{
    enum class Kind { Brush, Area };
    Kind kind = Kind::Brush;
    // Brush: half the width as a fraction of the shorter side; points as fractions, top-left origin.
    double radius = 0;
    std::vector<CurvePoint> points;
    // Area: a bitmap over the whole picture as run lengths (not removed / removed…), grown by `grow`.
    int width = 0;
    int height = 0;
    std::vector<int> runs;
    double grow = defaultGrow;

    static constexpr double defaultGrow = 0.015;
    static constexpr int maxAreaSide = 192;
    /// More points in one brush stroke are not rendered (the stroke is kept as it is in the recipe).
    static constexpr int maximumBrushPoints = 4096;

    bool operator==(const RetouchStroke &) const = default;
    /// The area's cells (0 or 255), row by row; empty when the runs do not fill the bitmap exactly.
    std::vector<uint8_t> cells() const;
    /// The covered area, grown, as fractions of a picture of `size` (x, y, width, height); nothing when empty.
    std::optional<std::array<double, 4>> bounds(QSizeF size) const;
    QJsonObject toJson() const;
    static std::optional<RetouchStroke> fromJson(const QJsonValue &value);
    /// Five decimals, as the recipe stores them.
    static double rounded(double value);
};

struct RawAdjustments
{
    /// The editor's ranges for the keys EDIT-FORMAT §3.2 gives none (recipes are clamped to them when read).
    static constexpr double maximumExposure = 4;
    static constexpr double minimumTemperature = 1000;
    static constexpr double maximumTemperature = 50000;

    double exposure = 0;
    std::optional<double> temperature;
    std::optional<double> tint;
    bool highlightRecovery = false;
    double shadowBoost = 0;
    std::optional<double> noiseReduction;
    std::optional<double> colorNoiseReduction;
    std::optional<double> detail;
    bool isIdentity() const { return *this == RawAdjustments(); }
    bool operator==(const RawAdjustments &) const = default;
};

struct LiveEffect
{
    /// Seconds; a Live Photo's motion is a few seconds long.
    static constexpr double maximumKeyFrameTime = 60;

    QString effect = QStringLiteral("live"); // live loop bounce longExposure
    std::optional<double> keyFrameTime;
    bool isIdentity() const { return effect == u"live" && !keyFrameTime; }
    bool changesStill() const { return effect == u"longExposure" || keyFrameTime.has_value(); }
    bool operator==(const LiveEffect &) const = default;
};

/// Crop, turns, straighten, mirror and every look setting (PhotoEdits in the Apple app).
struct PhotoEdits
{
    int rotation = 0;
    double straighten = 0;
    bool flipped = false;
    Aspect aspect = Aspect::Original;
    std::optional<CropRect> crop;
    bool aspectLocked = false;
    bool autoEnhance = false;
    Filter filter = Filter::None;
    Adjustments adjustments;
    ToneCurves curves;
    ColorMixer colorMixer;
    std::vector<MaskAdjustment> masks;

    bool operator==(const PhotoEdits &) const = default;
    /// What changes nothing taken out (a lock alone, a full crop, masks without adjustments).
    PhotoEdits normalized() const;
    bool isIdentity() const { return normalized() == PhotoEdits(); }
    bool changesOnlyGeometry() const;
    bool hasGeometry() const;

    /// A quarter turn as the user sees it; the crop turns with it.
    void rotate(bool clockwise);
    /// Mirrors left to right as the user sees it; the crop is mirrored with it.
    void flip();
};

/// Of a picture of `size` after straighten, turns and mirror: the area the edits keep; nothing for all of it.
std::optional<CropRect> cropArea(const PhotoEdits &edits, QSizeF size);
/// Where a straightened picture lies, as Core Image computes it (y up, origin at the picture's bottom left): turned
/// around the origin, the turned bounds rounded out to whole pixels, the largest rectangle of the picture's aspect
/// centred in them (`left` … `top`), and the whole pixels it touches (`x0`, `y0`, `width`, `height`).
struct StraightenFrame
{
    double left = 0, right = 0, bottom = 0, top = 0;
    int x0 = 0, y0 = 0, width = 0, height = 0;
};
StraightenFrame straightenFrame(QSize size, double degrees);
/// The size of a picture of `size` after the edits' geometry (crop included when `crops`).
QSize editedSize(const PhotoEdits &edits, QSize size, bool crops = true);

class EditRecipe
{
public:
    static constexpr int currentVersion = 2;
    static constexpr int maximumMasks = 8;
    /// Removed objects beyond this are not rendered (each one fills again with the earlier ones it touches, so the
    /// cost grows with the square of the count); they stay in the recipe as they are.
    static constexpr int maximumStrokes = 64;
    static inline const QString format = QStringLiteral("nextcloud-photos-edit");

    struct Original
    {
        QString name;
        QString etag;
        std::optional<int> width;
        std::optional<int> height;
        bool operator==(const Original &) const = default;
    };

    enum class ParseError { None, NotARecipe, NewerFormat };
    struct ParseResult;

    EditRecipe();

    /// Reads a recipe. A newer format is reported as such (EDIT-FORMAT §3.1: show the original, never overwrite).
    static ParseResult parse(const QByteArray &json);
    static ParseResult parse(const QJsonObject &object);
    /// The JSON (pretty, keys sorted): the object it was read from with the known keys rewritten, so keys of other
    /// apps stay (§7.4). Writes `requiredVersion()`.
    QJsonObject toJsonObject() const;
    QByteArray toJson(bool compact = false) const;

    /// The format version the recipe was read with (1 for a new one).
    int version = 1;
    QDateTime updatedAt;
    PhotoEdits edits;
    std::optional<RawAdjustments> raw;
    std::optional<LiveEffect> live;
    std::vector<RetouchStroke> retouch;
    std::optional<Original> original;

    bool isIdentity() const;
    int requiredVersion() const;
    bool changesStill() const;
    /// A short fingerprint of what the recipe renders (not of when it was made): the key of cached renditions.
    QString renderingDigest() const;

    /// The look (everything but geometry, Live effect, removed objects, original): what Copy Edits copies (§5).
    EditRecipe look() const;
    /// `look` applied on this recipe: the look replaced, geometry, Live and removed objects kept. RAW settings are
    /// taken only when `developsRaw`.
    void applyLook(const EditRecipe &look, bool developsRaw);
    bool hasLook() const;

    bool operator==(const EditRecipe &other) const;

    static QString formatDate(const QDateTime &date);
    static QDateTime parseDate(const QString &text);

private:
    /// The JSON the recipe was read from (unknown keys are kept on rewrite).
    QJsonObject m_source;
    /// Masks and strokes of kinds this version does not know, beyond the limits, or (masks) without any adjustment
    /// this version knows: kept on rewrite as they were, never rendered.
    QJsonArray m_unknownMasks;
    QJsonArray m_unknownStrokes;
};

struct EditRecipe::ParseResult
{
    std::optional<EditRecipe> recipe;
    ParseError error = ParseError::None;
    int version = 0;
};

} // namespace ncp::edit
