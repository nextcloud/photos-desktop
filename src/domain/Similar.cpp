// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosDomain/Similarity.swift, SimilarShots.swift, CopyStacks.swift (the rules); the
// fingerprints (dHash, pHash, colour histogram) are this app's own, see Similar.h.

#include "Similar.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace ncp::domain {

QByteArray SimilarPrint::histogramBytes() const
{
    QByteArray bytes(qsizetype(histogram.size() * 2), char(0));
    for (size_t i = 0; i < histogram.size(); ++i) {
        bytes[qsizetype(i * 2)] = char(histogram[i] & 0xff);
        bytes[qsizetype(i * 2 + 1)] = char(histogram[i] >> 8);
    }
    return bytes;
}

std::array<quint16, 64> SimilarPrint::histogramFromBytes(const QByteArray &bytes)
{
    std::array<quint16, 64> result{};
    if (bytes.size() != qsizetype(result.size() * 2))
        return result;
    for (size_t i = 0; i < result.size(); ++i)
        result[i] = quint16(quint8(bytes[qsizetype(i * 2)]) | (quint16(quint8(bytes[qsizetype(i * 2 + 1)])) << 8));
    return result;
}

namespace Similarity {

std::vector<double> lumaGrid(const CullPixels &image, int columns, int rows)
{
    std::vector<double> sums(size_t(columns) * size_t(rows), 0);
    std::vector<int> counts(sums.size(), 0);
    if (!image.isValid() || columns <= 0 || rows <= 0)
        return sums;
    const uint8_t *p = image.data();
    for (int y = 0; y < image.height; ++y) {
        const int row = std::min(rows - 1, int(qint64(y) * rows / image.height));
        const uint8_t *line = p + size_t(y) * size_t(image.width) * 4;
        for (int x = 0; x < image.width; ++x) {
            const int column = std::min(columns - 1, int(qint64(x) * columns / image.width));
            const uint8_t *px = line + size_t(x) * 4;
            const size_t cell = size_t(row) * size_t(columns) + size_t(column);
            sums[cell] += CullLoupe::luma(px[0], px[1], px[2]);
            ++counts[cell];
        }
    }
    for (size_t i = 0; i < sums.size(); ++i)
        sums[i] = counts[i] > 0 ? sums[i] / counts[i] : 0;
    return sums;
}

quint64 dhash(const CullPixels &image)
{
    const auto grid = lumaGrid(image, 9, 8);
    quint64 bits = 0;
    int bit = 0;
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x, ++bit) {
            if (grid[size_t(y * 9 + x)] < grid[size_t(y * 9 + x + 1)])
                bits |= quint64(1) << bit;
        }
    }
    return bits;
}

quint64 phash(const CullPixels &image)
{
    constexpr int n = 32;
    constexpr int k = 8;
    const auto grid = lumaGrid(image, n, n);
    // cos((2x + 1) u π / 2n) for the 8 lowest frequencies.
    static const auto table = [] {
        std::array<std::array<double, n>, k> t{};
        for (int u = 0; u < k; ++u)
            for (int x = 0; x < n; ++x)
                t[size_t(u)][size_t(x)] = std::cos((2.0 * x + 1.0) * u * std::numbers::pi / (2.0 * n));
        return t;
    }();
    // Separable DCT: rows first (8 coefficients per row), then columns.
    std::array<std::array<double, k>, n> rows{};
    for (int y = 0; y < n; ++y)
        for (int u = 0; u < k; ++u) {
            double sum = 0;
            for (int x = 0; x < n; ++x)
                sum += grid[size_t(y * n + x)] * table[size_t(u)][size_t(x)];
            rows[size_t(y)][size_t(u)] = sum;
        }
    std::array<double, k * k> coefficients{};
    for (int v = 0; v < k; ++v)
        for (int u = 0; u < k; ++u) {
            double sum = 0;
            for (int y = 0; y < n; ++y)
                sum += rows[size_t(y)][size_t(u)] * table[size_t(v)][size_t(y)];
            coefficients[size_t(v * k + u)] = sum;
        }
    // The median of the AC coefficients (DC left out: it is only the brightness).
    std::vector<double> ac(coefficients.begin() + 1, coefficients.end());
    std::nth_element(ac.begin(), ac.begin() + ptrdiff_t(ac.size() / 2), ac.end());
    const double median = ac[ac.size() / 2];
    quint64 bits = 0;
    for (size_t i = 1; i < coefficients.size(); ++i) {
        if (coefficients[i] > median)
            bits |= quint64(1) << i;
    }
    return bits;
}

std::array<quint16, 64> colourHistogram(const CullPixels &image)
{
    std::array<quint16, 64> result{};
    if (!image.isValid())
        return result;
    // Soft binning: each channel value is shared between the two nearest of the 4 levels (centres 32, 96, 160, 224),
    // so a small change of brightness or white balance moves weight gradually instead of from bin to bin.
    struct Split
    {
        int low, high;
        double highWeight;
    };
    static const auto splits = [] {
        std::array<Split, 256> table{};
        for (int v = 0; v < 256; ++v) {
            const double t = std::clamp((v - 32) / 64.0, 0.0, 3.0);
            const int low = std::min(int(t), 2);
            table[size_t(v)] = {low, low + 1, t - low};
        }
        return table;
    }();
    std::array<double, 64> weights{};
    const uint8_t *p = image.data();
    for (qsizetype i = 0; i < image.bytes.size(); i += 4) {
        const auto &r = splits[p[i]];
        const auto &g = splits[p[i + 1]];
        const auto &b = splits[p[i + 2]];
        for (int dr = 0; dr < 2; ++dr) {
            const double wr = dr ? r.highWeight : 1 - r.highWeight;
            const int br = dr ? r.high : r.low;
            for (int dg = 0; dg < 2; ++dg) {
                const double wg = wr * (dg ? g.highWeight : 1 - g.highWeight);
                const int bg = dg ? g.high : g.low;
                weights[size_t(br * 16 + bg * 4 + b.low)] += wg * (1 - b.highWeight);
                weights[size_t(br * 16 + bg * 4 + b.high)] += wg * b.highWeight;
            }
        }
    }
    const double total = double(image.width) * image.height;
    for (size_t i = 0; i < weights.size(); ++i)
        result[i] = quint16(std::lround(weights[i] / total * 65535.0));
    return result;
}

SimilarPrint print(const CullPixels &image)
{
    SimilarPrint result;
    result.dhash = dhash(image);
    result.phash = phash(image);
    result.histogram = colourHistogram(image);
    result.sharpness = CullLoupe::laplacianVariance(image);
    return result;
}

int hamming(quint64 a, quint64 b)
{
    return std::popcount(a ^ b);
}

double histogramIntersection(const std::array<quint16, 64> &a, const std::array<quint16, 64> &b)
{
    qint64 sum = 0;
    for (size_t i = 0; i < a.size(); ++i)
        sum += std::min(a[i], b[i]);
    return std::min(1.0, double(sum) / 65535.0);
}

double score(const SimilarPrint &a, const SimilarPrint &b)
{
    const double p = 1.0 - hamming(a.phash, b.phash) / 64.0;
    const double d = 1.0 - hamming(a.dhash, b.dhash) / 64.0;
    const double c = histogramIntersection(a.histogram, b.histogram);
    return 0.5 * p + 0.2 * d + 0.3 * c;
}

std::vector<Match> nearest(const SimilarPrint &source, const std::vector<std::pair<FileId, SimilarPrint>> &candidates,
                           FileId excluding, double threshold, int limit)
{
    std::vector<Match> result;
    for (const auto &[id, print] : candidates) {
        if (id == excluding)
            continue;
        const double s = score(source, print);
        if (s >= threshold)
            result.push_back({id, s});
    }
    std::sort(result.begin(), result.end(), [](const Match &a, const Match &b) {
        return a.score != b.score ? a.score > b.score : a.id < b.id;
    });
    if (limit >= 0 && result.size() > size_t(limit))
        result.resize(size_t(limit));
    return result;
}

} // namespace Similarity

namespace SimilarShots {

QString baseName(const QString &fileName)
{
    const qsizetype dot = fileName.lastIndexOf(u'.');
    const QString stem = dot > 0 ? fileName.left(dot) : fileName;
    return stem.normalized(QString::NormalizationForm_C).toLower();
}

bool isCopy(const Photo &photo, const Photo &other)
{
    if (photo.size > 0 && photo.size == other.size && qint64(std::floor(photo.date)) == qint64(std::floor(other.date)))
        return true;
    return photo.directory == other.directory && std::abs(photo.date - other.date) <= Similarity::copyGap
           && baseName(photo.name) == baseName(other.name);
}

Builder::Builder(double threshold, double gap)
    : m_threshold(threshold)
    , m_gap(gap)
{
}

void Builder::add(const Photo &photo)
{
    if (!m_last || photo.date < m_last->date || photo.date - m_last->date > m_gap) {
        close();
        m_current = {{photo}};
        m_last = photo;
        return;
    }
    if (isCopy(photo, *m_last)) {
        m_current.back().push_back(photo);
    } else if (Similarity::score(m_last->print, photo.print) >= m_threshold) {
        m_current.push_back({photo});
    } else {
        close();
        m_current = {{photo}};
    }
    m_last = photo;
}

std::vector<Group> Builder::finish()
{
    close();
    m_last.reset();
    std::vector<Group> result(m_groups.rbegin(), m_groups.rend());
    m_groups.clear();
    return result;
}

void Builder::close()
{
    if (m_current.size() >= 2) {
        if (auto g = group(m_current))
            m_groups.push_back(std::move(*g));
    }
    m_current.clear();
}

std::vector<Group> groups(std::vector<Photo> photos, double threshold, double gap)
{
    std::sort(photos.begin(), photos.end(), [](const Photo &a, const Photo &b) {
        return a.date != b.date ? a.date < b.date : a.id < b.id;
    });
    Builder builder(threshold, gap);
    for (const auto &photo : photos)
        builder.add(photo);
    return builder.finish();
}

std::optional<Group> group(const std::vector<std::vector<Photo>> &shots)
{
    if (shots.size() < 2)
        return std::nullopt;
    // The best shot: a favourite (a shot counts as one when any of its files is), else the sharpest, else the middle.
    std::vector<size_t> pool;
    for (size_t i = 0; i < shots.size(); ++i) {
        if (std::any_of(shots[i].begin(), shots[i].end(), [](const Photo &p) { return p.isFavorite; }))
            pool.push_back(i);
    }
    Group::Reason reason = Group::Reason::Favorite;
    if (pool.empty()) {
        for (size_t i = 0; i < shots.size(); ++i)
            pool.push_back(i);
        reason = Group::Reason::Middle;
    }
    auto sharpness = [&](size_t shot) {
        double best = 0;
        for (const auto &p : shots[shot])
            best = std::max(best, p.print.sharpness);
        return best;
    };
    size_t bestShot = pool[pool.size() / 2];
    if (pool.size() > 1) {
        const auto sharpest = std::max_element(pool.begin(), pool.end(),
                                               [&](size_t a, size_t b) { return sharpness(a) < sharpness(b); });
        if (sharpness(*sharpest) > 0) {
            bestShot = *sharpest;
            if (reason != Group::Reason::Favorite)
                reason = Group::Reason::Sharpest;
        }
    } else {
        bestShot = pool.front();
    }
    Group result;
    result.reason = reason;
    for (size_t i = 0; i < shots.size(); ++i) {
        QList<FileId> files;
        for (const auto &p : shots[i]) {
            files.append(p.id);
            result.ids.append(p.id);
            if (i == bestShot)
                result.kept.append(p.id);
            else if (p.canDelete) {
                result.others.append(p.id);
                result.bytes += p.size;
            }
        }
        result.shots.append(files);
    }
    if (result.others.isEmpty())
        return std::nullopt;
    // The file shown: a favourite file of the best shot, else its sharpest, else its first.
    const auto &best = shots[bestShot];
    auto favorite = std::find_if(best.begin(), best.end(), [](const Photo &p) { return p.isFavorite; });
    if (favorite != best.end()) {
        result.best = favorite->id;
    } else {
        result.best = std::max_element(best.begin(), best.end(), [](const Photo &a, const Photo &b) {
                          return a.print.sharpness < b.print.sharpness;
                      })->id;
    }
    return result;
}

QList<FileId> moment(FileId source, double sourceDate, const std::vector<std::tuple<FileId, double, double>> &matches,
                     double threshold, double gap)
{
    std::vector<std::pair<double, FileId>> sorted;
    for (const auto &[id, date, similarity] : matches) {
        if (similarity >= threshold && id != source)
            sorted.emplace_back(date, id);
    }
    sorted.emplace_back(sourceDate, source);
    std::sort(sorted.begin(), sorted.end());
    const auto position = size_t(std::find_if(sorted.begin(), sorted.end(), [&](const auto &e) { return e.second == source; })
                                 - sorted.begin());
    size_t lower = position;
    while (lower > 0 && sorted[lower].first - sorted[lower - 1].first <= gap)
        --lower;
    size_t upper = position;
    while (upper + 1 < sorted.size() && sorted[upper + 1].first - sorted[upper].first <= gap)
        ++upper;
    QList<FileId> result;
    for (size_t i = lower; i <= upper; ++i)
        result.append(sorted[i].second);
    return result;
}

} // namespace SimilarShots

} // namespace ncp::domain
