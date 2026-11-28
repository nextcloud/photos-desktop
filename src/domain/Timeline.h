// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Pure algorithms of the timeline (SPEC §6.4): grouping into months and local calendar days, sections per zoom level,
// the grid layout with section headers, header labels. No I/O, no GUI.
// Ported from photos-apple: PhotosDomain/TimelineSections.swift, GridLayout.swift, LibraryZoom.swift.

#pragma once

#include <QDate>
#include <QList>
#include <QRectF>
#include <QString>

#include <functional>
#include <vector>

namespace ncp::domain {

struct Range
{
    int lower = 0;
    int upper = 0;
    int count() const { return upper - lower; }
    bool contains(int i) const { return i >= lower && i < upper; }
    bool operator==(const Range &) const = default;
};

struct TimelineDay
{
    int id = 0; // YYYYMMDD
    QDate date;
    Range range;
};

struct TimelineMonth
{
    int id = 0; // YYYYMM
    QDate date;
    Range range;
    std::vector<TimelineDay> days;
    int year() const { return id / 100; }
};

enum class Granularity { Day, Month, Year };

struct TimelineSection
{
    int id = 0;
    QDate date;
    Range range;
    Granularity granularity = Granularity::Day;
    bool startsMonth = false;
    int year = 0;
};

namespace Timeline {
/// Groups timestamps (Unix seconds, newest first) by local calendar month and day. `utcOffset` returns the offset
/// to apply to a timestamp (for tests and for capture time zones); by default the system's local time.
std::vector<TimelineMonth> group(const std::vector<double> &timestamps,
                                 const std::function<int(double)> &utcOffset = {});
std::vector<TimelineSection> sections(const std::vector<TimelineMonth> &months, Granularity granularity);
struct YearStart
{
    int year;
    int firstIndex;
};
std::vector<YearStart> years(const std::vector<TimelineMonth> &months);
} // namespace Timeline

/// "Today", "Yesterday", a weekday within the last week, else a date; months as "March 2026".
namespace HeaderLabel {
QString day(const QDate &date, const QDate &today = QDate::currentDate());
QString month(const QDate &date);
QString year(int year);
} // namespace HeaderLabel

/// Zoom levels of the library grid: columns for a width, and the section granularity of each level (SPEC §17.5).
namespace LibraryZoom {
/// Target tile sizes in device-independent pixels, from large to small.
const std::vector<double> &tileSizes();
int defaultLevel();
int columns(int level, double width);
Granularity granularity(int level);
} // namespace LibraryZoom

/// Lays out sections as header + rows of square cells (SPEC §6.4).
class GridLayout
{
public:
    struct Header
    {
        int section;
        double y;
        double height;
    };

    void update(const std::vector<TimelineSection> &sections, int itemCount, double width, int columns, double spacing,
                double headerHeight, bool showHeaders);

    double contentHeight() const { return m_height; }
    double cellSize() const { return m_cell; }
    int columns() const { return m_columns; }
    QRectF rectForItem(int index) const;
    /// The item at a point in content coordinates, or -1.
    int itemAt(double x, double y) const;
    /// Items whose cells intersect the band [top, bottom).
    Range itemsIn(double top, double bottom) const;
    /// Headers intersecting the band.
    std::vector<Header> headersIn(double top, double bottom) const;
    /// The section shown at a content y.
    int sectionAt(double y) const;
    double sectionTop(int section) const;
    const std::vector<TimelineSection> &sections() const { return m_sections; }
    int itemCount() const { return m_itemCount; }
    /// The item in the row above/below (keyboard navigation).
    int itemAbove(int index) const;
    int itemBelow(int index) const;

private:
    struct Block
    {
        double top;        // header top
        double itemsTop;   // first row top
        double bottom;     // after the last row
        Range range;
        int rows;
    };
    int sectionOf(int index) const;
    std::vector<TimelineSection> m_sections;
    std::vector<Block> m_blocks;
    double m_width = 0, m_cell = 0, m_spacing = 0, m_headerHeight = 0, m_height = 0;
    int m_columns = 1;
    int m_itemCount = 0;
};

/// Picks a preview bucket (64/256/1024/4096) for a tile of `pixels` device pixels (SPEC §5.5.1, §18.1.1).
int previewBucket(double pixels);

} // namespace ncp::domain
