// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TileDecode.h"

#include <algorithm>
#include <cmath>

namespace ncp::domain::TileDecode {

int step(double devicePixels)
{
    const int pixels = int(std::ceil(std::max(1.0, devicePixels)));
    // Steps of a quarter of the power of two below: 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, …
    int base = 64;
    if (pixels <= base)
        return base;
    while (base * 2 < pixels)
        base *= 2;
    const int quarter = base / 4;
    return std::min(base * 2, (pixels + quarter - 1) / quarter * quarter);
}

QSize decodedSize(const QSize &source, int side, bool fill, int maxLong)
{
    if (!source.isValid() || source.isEmpty() || side <= 0)
        return source;
    const double shorter = std::min(source.width(), source.height());
    const double longer = std::max(source.width(), source.height());
    double scale = double(side) / (fill ? shorter : longer);
    if (maxLong > 0)
        scale = std::min(scale, double(maxLong) / longer);
    if (scale >= 1)
        return source;
    return QSize(std::max(1, int(std::ceil(source.width() * scale))), std::max(1, int(std::ceil(source.height() * scale))));
}

QSize decodedSizeCovering(const QSize &source, const QSize &box, int maxLong)
{
    if (!source.isValid() || source.isEmpty() || box.width() <= 0 || box.height() <= 0)
        return source;
    double scale = std::max(double(box.width()) / source.width(), double(box.height()) / source.height());
    if (maxLong > 0)
        scale = std::min(scale, double(maxLong) / std::max(source.width(), source.height()));
    if (scale >= 1)
        return source;
    return QSize(std::max(1, int(std::ceil(source.width() * scale))), std::max(1, int(std::ceil(source.height() * scale))));
}

bool reusable(int cachedSide, int wantedSide)
{
    return cachedSide >= wantedSide && cachedSide * 2 <= wantedSide * 3;
}

} // namespace ncp::domain::TileDecode
