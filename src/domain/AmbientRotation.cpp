// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosCore/Ambient/AmbientRotation.swift.

#include "AmbientRotation.h"

#include <cmath>
#include <numeric>
#include <utility>

namespace ncp::domain::AmbientRotation {

namespace {
struct SplitMix64
{
    quint64 state;
    quint64 next()
    {
        state += 0x9e3779b97f4a7c15ULL;
        quint64 value = state;
        value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
        return value ^ (value >> 31);
    }
};
} // namespace

quint64 seed(const QString &text)
{
    quint64 hash = 0xcbf29ce484222325ULL;
    for (const char byte : text.toUtf8()) {
        hash ^= quint64(quint8(byte));
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

std::vector<int> shuffledOrder(int count, quint64 seed)
{
    std::vector<int> order(size_t(std::max(count, 0)));
    std::iota(order.begin(), order.end(), 0);
    if (count <= 1)
        return order;
    SplitMix64 generator{seed};
    for (int i = count - 1; i > 0; --i) {
        const int other = int(generator.next() % quint64(i + 1));
        std::swap(order[size_t(i)], order[size_t(other)]);
    }
    return order;
}

qint64 slot(double unixSeconds, double interval)
{
    if (interval <= 0)
        return 0;
    return qint64(std::floor(unixSeconds / interval));
}

double startOfSlot(qint64 slot, double interval)
{
    return double(slot) * interval;
}

std::optional<int> index(qint64 slot, int count, std::optional<quint64> seed)
{
    if (count <= 0)
        return std::nullopt;
    const int position = int(((slot % count) + count) % count);
    if (!seed)
        return position;
    return shuffledOrder(count, *seed)[size_t(position)];
}

Orientation orientation(int width, int height)
{
    if (width <= 0 || height <= 0)
        return Orientation::Square;
    const double ratio = double(width) / double(height);
    return ratio > 1.1 ? Orientation::Landscape : ratio < 0.9 ? Orientation::Portrait : Orientation::Square;
}

bool fits(Orientation photo, Orientation screen)
{
    return photo == Orientation::Square || screen == Orientation::Square || photo == screen;
}

std::optional<int> next(int position, const std::vector<int> &order, const std::vector<Orientation> &orientations,
                        Orientation screen)
{
    if (order.empty())
        return std::nullopt;
    const int count = int(order.size());
    const int start = ((position % count) + count) % count;
    for (int step = 0; step < count; ++step) {
        const int candidate = (start + step) % count;
        const int index = order[size_t(candidate)];
        if (index >= 0 && index < int(orientations.size()) && fits(orientations[size_t(index)], screen))
            return candidate;
    }
    return start;
}

QRect fillCrop(QSize image, QSize target)
{
    if (image.isEmpty() || target.isEmpty())
        return QRect(QPoint(0, 0), image);
    const double imageAspect = double(image.width()) / image.height();
    const double targetAspect = double(target.width()) / target.height();
    if (imageAspect > targetAspect) {
        const int width = std::max(1, int(std::lround(image.height() * targetAspect)));
        return QRect((image.width() - width) / 2, 0, width, image.height());
    }
    const int height = std::max(1, int(std::lround(image.width() / targetAspect)));
    return QRect(0, (image.height() - height) / 2, image.width(), height);
}

} // namespace ncp::domain::AmbientRotation
