// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Show Similar" and the "Similar shots" of Clean up (SPEC-2026-11-27 §7.1 row §15.5, §9; Apple §15.5, §19.3) with
// classic image fingerprints instead of Vision feature prints: a difference hash (dHash), a DCT perceptual hash (pHash)
// and a coarse colour histogram per photo, made from the cached 256 px preview. Two photos are as alike as a score in
// 0…1 made of the three; the rules on top (thresholds, the 10-minute series gap, best shot, copies of one shot) are
// Apple's. Pure. Ported from photos-apple: PhotosDomain/Similarity.swift (thresholds, SimilarSeries),
// SimilarShots.swift (Builder, groups, isCopy), CopyStacks.swift (baseName, maximumGap).
//
// Deviations from the Apple app (the fingerprints differ, so the numbers do):
// - The score is not a cosine of feature prints: 0.5 × pHash agreement + 0.2 × dHash agreement + 0.3 × colour
//   histogram intersection (agreement = 1 − Hamming distance / 64). Unrelated photos score around 0.5.
// - `similarThreshold` (0.62 in Apple) is 0.72 here and `seriesThreshold` (0.84 in Apple) is 0.80. Calibrated the
//   same way as Apple's, on the 256 px previews of the test library (461 photos, 106 030 pairs): 99 % of pairs score
//   below 0.643 and 99.9 % below 0.688 (Apple: 99 % of unrelated pairs below 0.56); the 7 pairs at 0.80 or more are
//   all shots of one scene. Edits of one photo: a 4 % shift scores at least 0.867, +15 brightness 0.909, half the
//   size 0.938, a 16 % crop 0.697 (Apple: strong crops above 0.74). tests/test_cull.cpp checks the same on synthetic
//   scenes.
// - Hashes describe the whole picture's layout and colour, not what it shows: two photos of one subject from very
//   different angles are not found (Vision would), a retake from the same spot is.
// - Best shot: a favourite, else the sharpest (Laplacian variance of the preview, `CullLoupe`), else the middle one;
//   Apple uses Vision's aesthetics score where this app has the classic sharpness (SPEC-2026-11-27 §7.1 row §21.4).

#pragma once

#include "domain/CullLoupe.h"
#include "model/Model.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace ncp::domain {

/// The fingerprint of one photo.
struct SimilarPrint
{
    quint64 dhash = 0;
    quint64 phash = 0;
    /// 64 bins (4 levels per RGB channel), fractions of the picture in 1/65535.
    std::array<quint16, 64> histogram{};
    /// Laplacian variance of the analysed preview (best-shot ranking).
    double sharpness = 0;

    /// The histogram as stored (128 bytes, little endian).
    QByteArray histogramBytes() const;
    static std::array<quint16, 64> histogramFromBytes(const QByteArray &bytes);
    bool operator==(const SimilarPrint &) const = default;
};

namespace Similarity {

/// Score at and above which a photo is offered as similar (Apple: cosine 0.62).
inline constexpr double similarThreshold = 0.72;
/// Score at and above which photos are shots of one scene: a burst, a retake (Apple: cosine 0.84).
inline constexpr double seriesThreshold = 0.80;
/// Photos further apart than this (seconds) are not one series, however alike.
inline constexpr double seriesGap = 10 * 60;
/// "Show Similar" lists at most this many photos.
inline constexpr int maxResults = 120;
/// Copies of one shot (RAW + JPEG) are taken at most this far apart (seconds).
inline constexpr double copyGap = 2;

/// The fingerprint of a picture (any size; 256 px previews are what the index uses).
SimilarPrint print(const CullPixels &image);
/// dHash: 9 × 8 luma grid, one bit per horizontal neighbour pair.
quint64 dhash(const CullPixels &image);
/// pHash: 32 × 32 luma grid, 2-D DCT, the 8 × 8 lowest frequencies against their median (DC left out).
quint64 phash(const CullPixels &image);
std::array<quint16, 64> colourHistogram(const CullPixels &image);
int hamming(quint64 a, quint64 b);
/// Σ min of two histograms, 0…1.
double histogramIntersection(const std::array<quint16, 64> &a, const std::array<quint16, 64> &b);
/// How alike two photos are, 0…1.
double score(const SimilarPrint &a, const SimilarPrint &b);

/// Area-averaged luma on a `columns` × `rows` grid (0–255).
std::vector<double> lumaGrid(const CullPixels &image, int columns, int rows);

struct Match
{
    FileId id = 0;
    double score = 0;
};
/// The photos among `candidates` at least `threshold` alike to `source`, most alike first, at most `limit`.
std::vector<Match> nearest(const SimilarPrint &source, const std::vector<std::pair<FileId, SimilarPrint>> &candidates,
                           FileId excluding, double threshold = similarThreshold, int limit = maxResults);

} // namespace Similarity

/// The "Similar shots" of Clean up: series of shots of one scene, their best shot and what deleting the others frees.
namespace SimilarShots {

/// One analysed photo, as the grouping needs it.
struct Photo
{
    FileId id = 0;
    double date = 0;
    SimilarPrint print;
    bool isFavorite = false;
    qint64 size = 0;
    QString name;
    QString directory;
    bool canDelete = true;
};

struct Group
{
    /// Every file of the series, in time order.
    QList<FileId> ids;
    /// The shots: the files of each (a shot and its copies), in time order.
    QList<QList<FileId>> shots;
    /// The file shown for the best shot.
    FileId best = 0;
    /// The files of the best shot: never offered for deletion.
    QList<FileId> kept;
    /// The files of the other shots the user may delete, in time order.
    QList<FileId> others;
    /// What deleting `others` frees.
    qint64 bytes = 0;
    enum class Reason { Favorite, Sharpest, Middle };
    Reason reason = Reason::Middle;
};

/// The name without extension, lower-cased (`IMG_1234.HEIC` and `img_1234.jpg` match).
QString baseName(const QString &fileName);
/// Two files of one shot: a copy in another format beside it, or the same file elsewhere (same size and second).
bool isCopy(const Photo &photo, const Photo &other);

/// Cuts photos, fed in order of (date, id), into series.
class Builder
{
public:
    explicit Builder(double threshold = Similarity::seriesThreshold, double gap = Similarity::seriesGap);
    void add(const Photo &photo);
    /// Ends the last series and returns every series, newest first (and starts over).
    std::vector<Group> finish();

private:
    void close();
    double m_threshold;
    double m_gap;
    std::vector<std::vector<Photo>> m_current;
    std::optional<Photo> m_last;
    std::vector<Group> m_groups;
};

/// All series among `photos` (any order), newest first.
std::vector<Group> groups(std::vector<Photo> photos, double threshold = Similarity::seriesThreshold,
                          double gap = Similarity::seriesGap);
/// The group of some shots, nothing when the user may delete none of the other shots.
std::optional<Group> group(const std::vector<std::vector<Photo>> &shots);

/// The moment a photo was taken in among the results of a search from it: the results at least `threshold` alike,
/// taken in a chain of shots no more than `gap` apart that reaches the photo. In time order, the photo included.
QList<FileId> moment(FileId source, double sourceDate, const std::vector<std::tuple<FileId, double, double>> &matches,
                     double threshold = Similarity::seriesThreshold, double gap = Similarity::seriesGap);

} // namespace SimilarShots

} // namespace ncp::domain
