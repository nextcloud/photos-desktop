// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Collages and cards (Apple §15.8.3, Apple §15.8.3): the four arrangements as pure geometry (grid, mosaic, prints,
// magazine), the crop that keeps a photo's focus in view, and the choice of photos from a memory or an album.
// Ported from photos-apple: PhotosDomain/CollageLayout.swift.

#pragma once

#include "model/Model.h"

#include <QList>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <vector>

namespace ncp::domain {

/// The arrangements a collage or card can have.
enum class CollageStyle {
    /// Equal cells in rows and columns.
    Grid,
    /// Rows of different heights that keep each photo close to its own shape (justified rows).
    Mosaic,
    /// Instant-photo prints with white borders, slightly turned, as if laid on a table.
    Prints,
    /// One large photo and a column or row of small ones, the title over the large one.
    Magazine
};

/// How many photos a style can hold.
int collageMaxPhotos(CollageStyle style);
QString collageStyleName(CollageStyle style);
CollageStyle collageStyleFromName(const QString &name);

/// A photo of a collage: its shape and the part that must stay visible (faces, the salient subject).
struct CollagePhoto
{
    qint64 id = 0;
    /// Width / height of the picture.
    double aspect = 1;
    /// The important part, in the picture's unit coordinates (0…1, origin top left). The whole picture when unknown.
    QRectF focus{0, 0, 1, 1};

    static CollagePhoto make(qint64 id, double aspect, const QRectF &focus = QRectF(0, 0, 1, 1));
};

/// Where one photo goes on the canvas.
struct CollageCell
{
    /// Position of the photo in the list the layout was made for.
    int index = 0;
    /// The cell (for a print: the whole print with its border), in canvas points.
    QRectF frame;
    /// Where the picture itself goes, in canvas points (inside `frame`).
    QRectF photoFrame;
    /// Rotation around the cell's centre, in degrees.
    double rotation = 0;
    /// The part of the picture shown, in its unit coordinates (origin top left); it has the shape of `photoFrame`.
    QRectF crop;
    /// Drawn as a print with a white border and a shadow.
    bool isPrint = false;
    bool operator==(const CollageCell &) const = default;
};

/// The arrangement of a whole collage.
struct CollageArrangement
{
    QSizeF canvas;
    std::vector<CollageCell> cells;
    /// Where the title goes; empty without a title.
    QRectF titleFrame;
    /// The title lies over a photo (light text on a shade) instead of on the background.
    bool titleOverPhoto = false;
    bool operator==(const CollageArrangement &) const = default;
};

/// The desktop editor's extra knobs; negative values keep the Apple app's proportions.
struct CollageSpacing
{
    /// Space around the collage, in canvas points.
    double margin = -1;
    /// Space between photos, in canvas points.
    double gutter = -1;
};

namespace CollageLayouts {
/// Makes the layout of `photos` (in this order; for Magazine the first one is the large one) on a canvas of `canvas`
/// points. Photos beyond the style's maximum are left out. `seed` varies the turn and offset of the prints.
CollageArrangement layout(CollageStyle style, const std::vector<CollagePhoto> &photos, const QSizeF &canvas, bool hasTitle,
                          quint64 seed = 0, const CollageSpacing &spacing = {});
/// The part of a picture shown in a cell of another shape: as large as possible, centred on the focus and inside the
/// picture. When the focus does not fit, its top (where faces are) is kept. Unit coordinates, origin top left.
QRectF crop(double imageAspect, double cellAspect, const QRectF &focus);
/// Columns and rows for `count` cells about as wide as high in `area`. On a tie the wider top row wins.
std::pair<int, int> gridShape(int count, const QRectF &area);
/// Splits a sequence of widths into `count` consecutive runs of about equal total (greedy, order kept).
QList<QList<int>> partition(const QList<double> &widths, int count);
} // namespace CollageLayouts

/// Chooses the photos of a collage from a memory or an album, and keeps the user's order.
namespace CollagePicker {
constexpr int defaultCount = 6;
/// Up to `count` photos (no videos, no screenshots): favourites first (at most half), then photos spread evenly over the
/// time the set covers. The best one comes first (the large one of a magazine layout), the others by time.
std::vector<MediaItem> pick(const std::vector<MediaItem> &items, int count = defaultCount, const QSet<qint64> &hasPeople = {});
/// `count` items evenly spaced through `items` (which are in time order).
std::vector<MediaItem> spread(const std::vector<MediaItem> &items, int count);
/// The order after the user swapped two photos.
QList<qint64> swapped(const QList<qint64> &order, qint64 first, qint64 second);
/// Photo quality as the Apple app scores a photo of the day (negative: never chosen).
double quality(const MediaItem &item, bool hasPeople = false);
} // namespace CollagePicker

/// A small deterministic random generator (SplitMix64) for layouts that must look the same every time.
class CollageRandom
{
public:
    explicit CollageRandom(quint64 seed)
        : m_state(seed + 0x9E3779B97F4A7C15ULL)
    {
    }
    quint64 next();
    /// A number in 0..<1.
    double unit() { return double(next() >> 11) / double(1ULL << 53); }

private:
    quint64 m_state;
};

} // namespace ncp::domain
