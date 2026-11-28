// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/CollageLayout.swift (and the quality score of PhotoOfTheDay.swift).

#include "CollageLayout.h"

#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ncp::domain {

int collageMaxPhotos(CollageStyle style)
{
    switch (style) {
    case CollageStyle::Grid:
    case CollageStyle::Mosaic:
        return 12;
    case CollageStyle::Prints:
        return 9;
    case CollageStyle::Magazine:
        return 7;
    }
    return 12;
}

QString collageStyleName(CollageStyle style)
{
    switch (style) {
    case CollageStyle::Grid:
        return QStringLiteral("grid");
    case CollageStyle::Mosaic:
        return QStringLiteral("mosaic");
    case CollageStyle::Prints:
        return QStringLiteral("polaroid"); // the Apple app's raw value
    case CollageStyle::Magazine:
        return QStringLiteral("magazine");
    }
    return QStringLiteral("grid");
}

CollageStyle collageStyleFromName(const QString &name)
{
    if (name == u"mosaic")
        return CollageStyle::Mosaic;
    if (name == u"polaroid" || name == u"prints")
        return CollageStyle::Prints;
    if (name == u"magazine")
        return CollageStyle::Magazine;
    return CollageStyle::Grid;
}

CollagePhoto CollagePhoto::make(qint64 id, double aspect, const QRectF &focus)
{
    CollagePhoto photo;
    photo.id = id;
    photo.aspect = aspect > 0 && std::isfinite(aspect) ? aspect : 1;
    const QRectF unit(0, 0, 1, 1);
    const QRectF clipped = focus.normalized().intersected(unit);
    photo.focus = clipped.isEmpty() ? unit : clipped;
    return photo;
}

quint64 CollageRandom::next()
{
    m_state += 0x9E3779B97F4A7C15ULL;
    quint64 z = m_state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

namespace CollageLayouts {

namespace {

double clamp(double value, double lower, double upper)
{
    return std::min(std::max(value, lower), upper);
}

CollageCell cell(int index, const CollagePhoto &photo, const QRectF &frame)
{
    const double aspect = frame.height() > 0 ? frame.width() / frame.height() : 1;
    return CollageCell{index, frame, frame, 0, crop(photo.aspect, aspect, photo.focus), false};
}

std::vector<CollageCell> grid(const std::vector<CollagePhoto> &photos, const QRectF &area, double gutter)
{
    const auto [columns, rows] = gridShape(int(photos.size()), area);
    const double height = (area.height() - gutter * (rows - 1)) / rows;
    std::vector<CollageCell> cells;
    for (int row = 0; row < rows; ++row) {
        const int first = row * columns;
        const int inRow = std::min(columns, int(photos.size()) - first);
        // A shorter last row: its cells share the whole width.
        const double width = (area.width() - gutter * (inRow - 1)) / inRow;
        for (int column = 0; column < inRow; ++column) {
            const QRectF frame(area.left() + column * (width + gutter), area.top() + row * (height + gutter), width, height);
            cells.push_back(cell(first + column, photos[size_t(first + column)], frame));
        }
    }
    return cells;
}

double rowHeight(const std::vector<CollagePhoto> &photos, const QList<int> &row, const QRectF &area, double gutter)
{
    double aspects = 0;
    for (const int index : row)
        aspects += photos[size_t(index)].aspect;
    return (area.width() - gutter * (row.size() - 1)) / aspects;
}

/// Justified rows: the number of rows whose natural height is closest to the area's, then stretched to fill it.
std::vector<CollageCell> mosaic(const std::vector<CollagePhoto> &photos, const QRectF &area, double gutter)
{
    QList<double> aspects;
    for (const auto &photo : photos)
        aspects.append(photo.aspect);
    QList<QList<int>> best;
    double bestError = std::numeric_limits<double>::infinity();
    for (int count = 1; count <= int(photos.size()); ++count) {
        const auto rows = partition(aspects, count);
        double height = 0;
        for (const auto &row : rows)
            height += rowHeight(photos, row, area, gutter);
        const double natural = height + gutter * (rows.size() - 1);
        const double error = std::abs(std::log(natural / area.height()));
        if (best.isEmpty() || error < bestError) {
            best = rows;
            bestError = error;
        }
    }
    if (best.isEmpty()) {
        QList<int> all;
        for (int i = 0; i < int(photos.size()); ++i)
            all.append(i);
        best = {all};
    }
    QList<double> heights;
    double total = 0;
    for (const auto &row : best) {
        heights.append(rowHeight(photos, row, area, gutter));
        total += heights.last();
    }
    const double available = area.height() - gutter * (best.size() - 1);
    const double scale = available / total;
    std::vector<CollageCell> cells;
    double y = area.top();
    for (int r = 0; r < best.size(); ++r) {
        const auto &row = best[r];
        const double height = heights[r] * scale;
        double x = area.left();
        const double widthTotal = area.width() - gutter * (row.size() - 1);
        double aspectTotal = 0;
        for (const int index : row)
            aspectTotal += photos[size_t(index)].aspect;
        for (int position = 0; position < row.size(); ++position) {
            const int index = row[position];
            // The last cell takes what rounding left over, so the row ends exactly at the edge.
            const double width =
                position == row.size() - 1 ? area.right() - x : widthTotal * photos[size_t(index)].aspect / aspectTotal;
            cells.push_back(cell(index, photos[size_t(index)], QRectF(x, y, width, height)));
            x += width + gutter;
        }
        y += height + gutter;
    }
    return cells;
}

std::vector<CollageCell> prints(const std::vector<CollagePhoto> &photos, const QRectF &area, quint64 seed)
{
    const auto [columns, rows] = gridShape(int(photos.size()), area);
    const double slotWidth = area.width() / columns;
    const double slotHeight = area.height() / rows;
    // A print is a square photo with a narrow border and a wide one at the bottom.
    const double printWidth = std::min(slotWidth * 0.94, slotHeight * 0.94 / 1.16);
    const double printHeight = printWidth * 1.16;
    const double border = printWidth * 0.06;
    CollageRandom random(seed);
    std::vector<CollageCell> cells;
    for (int index = 0; index < int(photos.size()); ++index) {
        const int row = index / columns;
        const int column = index % columns;
        const int inRow = std::min(columns, int(photos.size()) - row * columns);
        // A shorter last row is centred.
        const double rowOffset = (columns - inRow) * slotWidth / 2;
        const double cx = area.left() + rowOffset + (column + 0.5) * slotWidth + (random.unit() - 0.5) * slotWidth * 0.06;
        const double cy = area.top() + (row + 0.5) * slotHeight + (random.unit() - 0.5) * slotHeight * 0.06;
        const QRectF frame(cx - printWidth / 2, cy - printHeight / 2, printWidth, printHeight);
        const QRectF photoFrame(frame.left() + border, frame.top() + border, printWidth - 2 * border, printWidth - 2 * border);
        const double rotation = (random.unit() - 0.5) * 12;
        cells.push_back(CollageCell{index, frame, photoFrame, rotation,
                                    crop(photos[size_t(index)].aspect, 1, photos[size_t(index)].focus), true});
    }
    return cells;
}

/// The first photo large (left on a wide canvas, on top on a tall one), the others in a column or row beside it.
std::vector<CollageCell> magazine(const std::vector<CollagePhoto> &photos, const QRectF &area, double gutter)
{
    if (photos.size() <= 1)
        return {cell(0, photos[0], area)};
    QList<int> others;
    for (int i = 1; i < int(photos.size()); ++i)
        others.append(i);
    const bool wide = area.width() >= area.height();
    QRectF hero, rest;
    if (wide) {
        const double width = (area.width() - gutter) * 0.64;
        hero = QRectF(area.left(), area.top(), width, area.height());
        rest = QRectF(hero.right() + gutter, area.top(), area.right() - hero.right() - gutter, area.height());
    } else {
        const double height = (area.height() - gutter) * 0.62;
        hero = QRectF(area.left(), area.top(), area.width(), height);
        rest = QRectF(area.left(), hero.bottom() + gutter, area.width(), area.bottom() - hero.bottom() - gutter);
    }
    std::vector<CollageCell> cells{cell(0, photos[0], hero)};
    // Up to three in one line beside the large photo; more in two lines.
    const int lines = others.size() > 3 ? 2 : 1;
    const int perLine = int(std::ceil(double(others.size()) / lines));
    for (int line = 0; line < lines; ++line) {
        const auto members = others.mid(line * perLine, perLine);
        if (members.isEmpty())
            continue;
        for (int position = 0; position < members.size(); ++position) {
            const int index = members[position];
            QRectF frame;
            if (wide) {
                const double lineWidth = (rest.width() - gutter * (lines - 1)) / lines;
                const double height = (rest.height() - gutter * (members.size() - 1)) / members.size();
                frame = QRectF(rest.left() + line * (lineWidth + gutter), rest.top() + position * (height + gutter), lineWidth,
                               height);
            } else {
                const double lineHeight = (rest.height() - gutter * (lines - 1)) / lines;
                const double width = (rest.width() - gutter * (members.size() - 1)) / members.size();
                frame = QRectF(rest.left() + position * (width + gutter), rest.top() + line * (lineHeight + gutter), width,
                               lineHeight);
            }
            cells.push_back(cell(index, photos[size_t(index)], frame));
        }
    }
    return cells;
}

} // namespace

CollageArrangement layout(CollageStyle style, const std::vector<CollagePhoto> &allPhotos, const QSizeF &canvas, bool hasTitle,
                          quint64 seed, const CollageSpacing &spacing)
{
    const std::vector<CollagePhoto> photos(allPhotos.begin(),
                                           allPhotos.begin() + std::min<size_t>(allPhotos.size(), size_t(collageMaxPhotos(style))));
    const double side = std::min(canvas.width(), canvas.height());
    const double margin = spacing.margin >= 0 ? spacing.margin : std::round(side * 0.04);
    const double gutter = spacing.gutter >= 0 ? spacing.gutter : std::round(side * 0.015);
    QRectF area = QRectF(QPointF(0, 0), canvas).adjusted(margin, margin, -margin, -margin);
    CollageArrangement result;
    result.canvas = canvas;
    if (hasTitle && style != CollageStyle::Magazine) {
        const double band = std::round(canvas.height() * 0.12);
        result.titleFrame = QRectF(area.left(), area.bottom() - band, area.width(), band);
        area.setHeight(area.height() - band - gutter);
    }
    if (photos.empty() || area.width() <= 0 || area.height() <= 0)
        return result;
    switch (style) {
    case CollageStyle::Grid:
        result.cells = grid(photos, area, gutter);
        break;
    case CollageStyle::Mosaic:
        result.cells = mosaic(photos, area, gutter);
        break;
    case CollageStyle::Prints:
        result.cells = prints(photos, area, seed);
        break;
    case CollageStyle::Magazine: {
        result.cells = magazine(photos, area, gutter);
        if (hasTitle && !result.cells.empty()) {
            const QRectF hero = result.cells.front().photoFrame;
            const double height = std::min(hero.height() * 0.3, canvas.height() * 0.16);
            result.titleFrame = QRectF(hero.left(), hero.bottom() - height, hero.width(), height);
        }
        result.titleOverPhoto = hasTitle;
        break;
    }
    }
    return result;
}

std::pair<int, int> gridShape(int count, const QRectF &area)
{
    int bestColumns = 1;
    int bestRows = count;
    double bestCost = std::numeric_limits<double>::infinity();
    for (int columns = 1; columns <= std::max(1, count); ++columns) {
        const int rows = int(std::ceil(double(count) / columns));
        const double cellAspect = (area.width() / columns) / (area.height() / std::max(rows, 1));
        const double cost = std::abs(std::log(cellAspect));
        if (cost <= bestCost + 1e-9) {
            bestColumns = columns;
            bestRows = rows;
            bestCost = cost;
        }
    }
    return {bestColumns, std::max(bestRows, 1)};
}

QList<QList<int>> partition(const QList<double> &widths, int count)
{
    count = std::max(1, std::min(count, int(widths.size())));
    double target = 0;
    for (const double width : widths)
        target += width;
    target /= count;
    QList<QList<int>> rows{{}};
    double sum = 0;
    for (int index = 0; index < widths.size(); ++index) {
        const double width = widths[index];
        const int remainingItems = int(widths.size()) - index;
        const int remainingRows = count - int(rows.size());
        // Start a new row when this one is full enough, or when every remaining row needs one of the remaining items.
        if (!rows.last().isEmpty() && remainingRows > 0 && (sum + width / 2 > target || remainingItems <= remainingRows)) {
            rows.append(QList<int>{});
            sum = 0;
        }
        rows.last().append(index);
        sum += width;
    }
    return rows;
}

QRectF crop(double imageAspect, double cellAspect, const QRectF &focus)
{
    if (imageAspect <= 0 || cellAspect <= 0)
        return QRectF(0, 0, 1, 1);
    if (cellAspect > imageAspect) {
        // The cell is wider: full width, part of the height.
        const double height = imageAspect / cellAspect;
        const double y = focus.height() <= height ? focus.center().y() - height / 2 : focus.top();
        return QRectF(0, clamp(y, 0, 1 - height), 1, height);
    }
    const double width = cellAspect / imageAspect;
    const double x = focus.center().x() - width / 2;
    return QRectF(clamp(x, 0, 1 - width), 0, width, 1);
}

} // namespace CollageLayouts

namespace CollagePicker {

double quality(const MediaItem &item, bool hasPeople)
{
    const QString mime = item.mimeType.toLower();
    if (mime == u"image/png" || mime == u"image/gif")
        return -1;
    const QString name = item.name.toLower();
    for (const char *word : {"screenshot", "screen shot", "bildschirmfoto", "capture d", "captura de pantalla", "schermafbeelding"}) {
        if (name.contains(QLatin1StringView(word)))
            return -1;
    }
    const int width = item.width.value_or(0);
    const int height = item.height.value_or(0);
    const double pixels = double(width) * height;
    if (width > 0 && height > 0 && pixels < 500'000)
        return -1;
    double score = 1;
    if (item.isFavorite)
        score += 3;
    if (hasPeople)
        score += 1.5;
    if (pixels >= 2'000'000)
        score += 1;
    if (!item.place.isEmpty())
        score += 0.25;
    if (width > 0 && height > 0) {
        const double aspect = double(width) / height;
        if (aspect < 0.45 || aspect > 2.2)
            score -= 1;
    }
    return score;
}

std::vector<MediaItem> spread(const std::vector<MediaItem> &items, int count)
{
    if (count <= 0 || items.empty())
        return {};
    if (int(items.size()) <= count)
        return items;
    const double step = double(items.size()) / count;
    std::vector<MediaItem> result;
    for (int i = 0; i < count; ++i)
        result.push_back(items[size_t(i * step + step / 2)]);
    return result;
}

std::vector<MediaItem> pick(const std::vector<MediaItem> &items, int count, const QSet<qint64> &hasPeople)
{
    std::vector<MediaItem> photos;
    for (const auto &item : items) {
        if (item.kind == MediaKind::Image && !item.isLivePhotoVideo && quality(item) >= 0)
            photos.push_back(item);
    }
    std::stable_sort(photos.begin(), photos.end(),
                     [](const MediaItem &a, const MediaItem &b) { return a.timestamp() < b.timestamp(); });
    if (count <= 0 || photos.empty())
        return {};
    std::vector<MediaItem> chosen;
    if (int(photos.size()) <= count) {
        chosen = photos;
    } else {
        std::vector<MediaItem> favorites;
        for (const auto &photo : photos) {
            if (photo.isFavorite)
                favorites.push_back(photo);
        }
        chosen = spread(favorites, std::min(int(favorites.size()), count / 2));
        QSet<qint64> taken;
        for (const auto &item : chosen)
            taken.insert(item.fileId);
        std::vector<MediaItem> rest;
        for (const auto &photo : photos) {
            if (!taken.contains(photo.fileId))
                rest.push_back(photo);
        }
        const auto more = spread(rest, count - int(chosen.size()));
        chosen.insert(chosen.end(), more.begin(), more.end());
    }
    const MediaItem *hero = nullptr;
    double heroScore = 0;
    for (const auto &item : chosen) {
        const double score = quality(item, hasPeople.contains(item.fileId));
        // The best score; among equals the oldest.
        if (!hero || score > heroScore || (score == heroScore && item.timestamp() < hero->timestamp())) {
            hero = &item;
            heroScore = score;
        }
    }
    if (!hero)
        return {};
    std::vector<MediaItem> result{*hero};
    std::vector<MediaItem> others;
    for (const auto &item : chosen) {
        if (item.fileId != hero->fileId)
            others.push_back(item);
    }
    std::stable_sort(others.begin(), others.end(),
                     [](const MediaItem &a, const MediaItem &b) { return a.timestamp() < b.timestamp(); });
    result.insert(result.end(), others.begin(), others.end());
    return result;
}

QList<qint64> swapped(const QList<qint64> &order, qint64 first, qint64 second)
{
    const auto a = order.indexOf(first);
    const auto b = order.indexOf(second);
    if (a < 0 || b < 0)
        return order;
    QList<qint64> result = order;
    result.swapItemsAt(a, b);
    return result;
}

} // namespace CollagePicker

} // namespace ncp::domain
