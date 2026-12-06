// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditRenderer.h"

#include "EditFittedData.h"
#include "EditMaskProviders.h"

#include <QColorSpace>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent/QtConcurrentMap>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ncp::edit {

namespace {

constexpr double pi = 3.14159265358979323846;

/// 0…1; not a number gives 0 (std::clamp passes NaN through, and int(NaN) as a table index is out of bounds).
inline float clamp01(float v)
{
    return v > 0 ? (v < 1 ? v : 1) : 0;
}

/// `low`…`high`; not a number gives `low`. For every value that becomes a table index.
template <typename T> inline T clampIndex(T v, T low, T high)
{
    return v > low ? (v < high ? v : high) : low;
}

inline float luma709(float r, float g, float b)
{
    return 0.2125f * r + 0.7154f * g + 0.0721f * b;
}

inline float luma601(float r, float g, float b)
{
    return 0.299f * r + 0.587f * g + 0.114f * b;
}

double srgbToLinearExact(double v)
{
    const double a = std::abs(v);
    const double l = a <= 0.04045 ? a / 12.92 : std::pow((a + 0.055) / 1.055, 2.4);
    return v < 0 ? -l : l;
}

double linearToSrgbExact(double v)
{
    const double a = std::abs(v);
    const double s = a <= 0.0031308 ? a * 12.92 : 1.055 * std::pow(a, 1 / 2.4) - 0.055;
    return v < 0 ? -s : s;
}

/// Tables for 0…1 (interpolated); values outside use the exact formula (Core Image works in extended range).
struct TransferTables
{
    static constexpr int size = 4096;
    std::array<float, size + 1> toLinear{};
    std::array<float, size + 1> toSrgb{};
    TransferTables()
    {
        for (int i = 0; i <= size; ++i) {
            toLinear[size_t(i)] = float(srgbToLinearExact(double(i) / size));
            toSrgb[size_t(i)] = float(linearToSrgbExact(double(i) / size));
        }
    }
};

const TransferTables &tables()
{
    static const TransferTables t;
    return t;
}

inline float lookup(const std::array<float, TransferTables::size + 1> &table, float v)
{
    const float position = v * TransferTables::size;
    const int index = int(position);
    const float fraction = position - float(index);
    if (index >= TransferTables::size)
        return table[TransferTables::size];
    return table[size_t(index)] + (table[size_t(index) + 1] - table[size_t(index)]) * fraction;
}

} // namespace

float srgbToLinear(float value)
{
    if (value >= 0 && value <= 1)
        return lookup(tables().toLinear, value);
    return float(srgbToLinearExact(value));
}

float linearToSrgb(float value)
{
    if (value >= 0 && value <= 1)
        return lookup(tables().toSrgb, value);
    return float(linearToSrgbExact(value));
}

void parallelRows(int height, const std::function<void(int, int)> &body)
{
    if (height <= 0)
        return;
    const int threads = std::max(1, QThread::idealThreadCount());
    const int chunks = std::min(height, threads * 4);
    if (chunks <= 1 || height < 32) {
        body(0, height);
        return;
    }
    std::vector<std::pair<int, int>> ranges;
    ranges.reserve(size_t(chunks));
    for (int i = 0; i < chunks; ++i)
        ranges.push_back({height * i / chunks, height * (i + 1) / chunks});
    QtConcurrent::blockingMap(ranges, [&body](const std::pair<int, int> &range) { body(range.first, range.second); });
}

// MARK: - Images

FloatImage FloatImage::fromImage(const QImage &image)
{
    if (image.isNull())
        return {};
    const bool hasAlpha = image.hasAlphaChannel();
    const QImage source = image.convertToFormat(hasAlpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
    FloatImage result(source.width(), source.height());
    if (hasAlpha)
        result.alpha.resize(size_t(result.width) * size_t(result.height));
    for (int y = 0; y < result.height; ++y) {
        const uchar *line = source.constScanLine(y);
        float *out = result.pixel(0, y);
        for (int x = 0; x < result.width; ++x) {
            out[x * 3] = line[x * 4] / 255.0f;
            out[x * 3 + 1] = line[x * 4 + 1] / 255.0f;
            out[x * 3 + 2] = line[x * 4 + 2] / 255.0f;
            if (hasAlpha)
                result.alpha[size_t(y) * size_t(result.width) + size_t(x)] = line[x * 4 + 3] / 255.0f;
        }
    }
    return result;
}

QImage FloatImage::toImage() const
{
    if (isNull())
        return {};
    const bool hasAlpha = !alpha.empty();
    QImage image(width, height, hasAlpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
    for (int y = 0; y < height; ++y) {
        uchar *line = image.scanLine(y);
        const float *in = pixel(0, y);
        for (int x = 0; x < width; ++x) {
            line[x * 4] = uchar(clamp01(in[x * 3]) * 255.0f + 0.5f);
            line[x * 4 + 1] = uchar(clamp01(in[x * 3 + 1]) * 255.0f + 0.5f);
            line[x * 4 + 2] = uchar(clamp01(in[x * 3 + 2]) * 255.0f + 0.5f);
            line[x * 4 + 3] = hasAlpha ? uchar(clamp01(alpha[size_t(y) * size_t(width) + size_t(x)]) * 255.0f + 0.5f) : 255;
        }
    }
    return image;
}

namespace {
/// Resamples `channels` floats per pixel: area average when shrinking, bilinear when growing.
std::vector<float> resample(const std::vector<float> &in, int w, int h, int channels, int nw, int nh)
{
    std::vector<float> out(size_t(nw) * size_t(nh) * size_t(channels));
    const double sx = double(w) / nw;
    const double sy = double(h) / nh;
    parallelRows(nh, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < nw; ++x) {
                float *o = out.data() + (size_t(y) * size_t(nw) + size_t(x)) * size_t(channels);
                if (sx > 1.5 || sy > 1.5) {
                    const int xa = int(x * sx), xb = std::max(xa + 1, std::min(w, int((x + 1) * sx)));
                    const int ya = int(y * sy), yb = std::max(ya + 1, std::min(h, int((y + 1) * sy)));
                    std::array<double, 4> sum{};
                    for (int yy = ya; yy < yb; ++yy) {
                        for (int xx = xa; xx < xb; ++xx) {
                            const float *p = in.data() + (size_t(yy) * size_t(w) + size_t(xx)) * size_t(channels);
                            for (int c = 0; c < channels; ++c)
                                sum[size_t(c)] += p[c];
                        }
                    }
                    const double n = double((xb - xa) * (yb - ya));
                    for (int c = 0; c < channels; ++c)
                        o[c] = float(sum[size_t(c)] / n);
                } else {
                    const double fx = std::clamp((x + 0.5) * sx - 0.5, 0.0, double(w - 1));
                    const double fy = std::clamp((y + 0.5) * sy - 0.5, 0.0, double(h - 1));
                    const int x0 = int(fx), y0i = int(fy);
                    const int x1 = std::min(w - 1, x0 + 1), y1i = std::min(h - 1, y0i + 1);
                    const float tx = float(fx - x0), ty = float(fy - y0i);
                    for (int c = 0; c < channels; ++c) {
                        const auto at = [&](int xx, int yy) {
                            return in[(size_t(yy) * size_t(w) + size_t(xx)) * size_t(channels) + size_t(c)];
                        };
                        const float a = at(x0, y0i) * (1 - tx) + at(x1, y0i) * tx;
                        const float b = at(x0, y1i) * (1 - tx) + at(x1, y1i) * tx;
                        o[c] = a * (1 - ty) + b * ty;
                    }
                }
            }
        }
    });
    return out;
}
} // namespace

FloatImage FloatImage::scaled(int w, int h) const
{
    w = std::max(1, w);
    h = std::max(1, h);
    if (w == width && h == height)
        return *this;
    FloatImage result;
    result.width = w;
    result.height = h;
    result.rgb = resample(rgb, width, height, 3, w, h);
    if (!alpha.empty())
        result.alpha = resample(alpha, width, height, 1, w, h);
    return result;
}

GrayImage GrayImage::scaled(int w, int h) const
{
    w = std::max(1, w);
    h = std::max(1, h);
    if (w == width && h == height)
        return *this;
    return {w, h, resample(values, width, height, 1, w, h)};
}

// MARK: - Blur

namespace {
std::vector<float> gaussianKernel(double sigma, double extent = 3)
{
    const int radius = std::max(1, int(std::ceil(sigma * extent)));
    std::vector<float> kernel(size_t(radius) * 2 + 1);
    double sum = 0;
    for (int i = -radius; i <= radius; ++i) {
        const double v = std::exp(-(i * i) / (2 * sigma * sigma));
        kernel[size_t(i + radius)] = float(v);
        sum += v;
    }
    for (auto &v : kernel)
        v = float(v / sum);
    return kernel;
}

/// Separable blur of `channels` floats per pixel, edges clamped.
void blurChannels(std::vector<float> &data, int w, int h, int channels, double sigma, double extent = 3)
{
    if (sigma < 0.3 || w <= 0 || h <= 0)
        return;
    const auto kernel = gaussianKernel(sigma, extent);
    const int radius = int(kernel.size() / 2);
    std::vector<float> temp(data.size());
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                for (int c = 0; c < channels; ++c) {
                    float sum = 0;
                    for (int k = -radius; k <= radius; ++k) {
                        const int xx = std::clamp(x + k, 0, w - 1);
                        sum += kernel[size_t(k + radius)] * data[(size_t(y) * size_t(w) + size_t(xx)) * size_t(channels) + size_t(c)];
                    }
                    temp[(size_t(y) * size_t(w) + size_t(x)) * size_t(channels) + size_t(c)] = sum;
                }
            }
        }
    });
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                for (int c = 0; c < channels; ++c) {
                    float sum = 0;
                    for (int k = -radius; k <= radius; ++k) {
                        const int yy = std::clamp(y + k, 0, h - 1);
                        sum += kernel[size_t(k + radius)] * temp[(size_t(yy) * size_t(w) + size_t(x)) * size_t(channels) + size_t(c)];
                    }
                    data[(size_t(y) * size_t(w) + size_t(x)) * size_t(channels) + size_t(c)] = sum;
                }
            }
        }
    });
}

/// Squared Euclidean distance transform (Felzenszwalb–Huttenlocher) of a binary mask: distance² to the nearest set pixel.
std::vector<float> distanceTransform(const std::vector<uint8_t> &mask, int w, int h)
{
    constexpr float inf = 1e20f;
    std::vector<float> d(size_t(w) * size_t(h));
    for (size_t i = 0; i < d.size(); ++i)
        d[i] = mask[i] ? 0 : inf;
    const auto pass = [](const float *f, float *out, int n, std::vector<int> &v, std::vector<float> &z) {
        int k = 0;
        v[0] = 0;
        z[0] = -inf;
        z[1] = inf;
        for (int q = 1; q < n; ++q) {
            float s = ((f[q] + float(q) * float(q)) - (f[v[size_t(k)]] + float(v[size_t(k)]) * float(v[size_t(k)]))) /
                      (2.0f * float(q - v[size_t(k)]));
            while (s <= z[size_t(k)]) {
                --k;
                s = ((f[q] + float(q) * float(q)) - (f[v[size_t(k)]] + float(v[size_t(k)]) * float(v[size_t(k)]))) /
                    (2.0f * float(q - v[size_t(k)]));
            }
            ++k;
            v[size_t(k)] = q;
            z[size_t(k)] = s;
            z[size_t(k) + 1] = inf;
        }
        k = 0;
        for (int q = 0; q < n; ++q) {
            while (z[size_t(k) + 1] < float(q))
                ++k;
            const float dq = float(q - v[size_t(k)]);
            out[q] = dq * dq + f[v[size_t(k)]];
        }
    };
    const int n = std::max(w, h);
    std::vector<int> v(static_cast<size_t>(n) + 1);
    std::vector<float> z(static_cast<size_t>(n) + 2);
    std::vector<float> f(static_cast<size_t>(n));
    std::vector<float> out(static_cast<size_t>(n));
    for (int x = 0; x < w; ++x) {
        for (int y = 0; y < h; ++y)
            f[size_t(y)] = d[size_t(y) * size_t(w) + size_t(x)];
        pass(f.data(), out.data(), h, v, z);
        for (int y = 0; y < h; ++y)
            d[size_t(y) * size_t(w) + size_t(x)] = out[size_t(y)];
    }
    for (int y = 0; y < h; ++y) {
        pass(d.data() + size_t(y) * size_t(w), out.data(), w, v, z);
        std::copy(out.begin(), out.begin() + w, d.begin() + std::ptrdiff_t(size_t(y) * size_t(w)));
    }
    return d;
}

/// The mask grown by `radius` pixels (a disc, as CIMorphologyMaximum).
std::vector<uint8_t> dilate(const std::vector<uint8_t> &mask, int w, int h, double radius)
{
    if (radius <= 0)
        return mask;
    const auto d = distanceTransform(mask, w, h);
    std::vector<uint8_t> out(mask.size());
    const float r2 = float(radius * radius);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = d[i] <= r2 ? 255 : 0;
    return out;
}
} // namespace

void EditRenderer::gaussianBlur(FloatImage &image, double sigma)
{
    blurChannels(image.rgb, image.width, image.height, 3, sigma);
}

void EditRenderer::gaussianBlur(GrayImage &image, double sigma)
{
    blurChannels(image.values, image.width, image.height, 1, sigma);
}

// MARK: - Formulas

EditRenderer::Pixel EditRenderer::exposure(Pixel p, double ev)
{
    const float factor = float(std::exp2(ev));
    return {linearToSrgb(srgbToLinear(p.r) * factor), linearToSrgb(srgbToLinear(p.g) * factor),
            linearToSrgb(srgbToLinear(p.b) * factor)};
}

namespace {
inline EditRenderer::Pixel toLinear(EditRenderer::Pixel p)
{
    return {srgbToLinear(p.r), srgbToLinear(p.g), srgbToLinear(p.b)};
}

inline EditRenderer::Pixel toSrgb(EditRenderer::Pixel p)
{
    return {linearToSrgb(p.r), linearToSrgb(p.g), linearToSrgb(p.b)};
}

inline float smoothStep(float t)
{
    t = clamp01(t);
    return t * t * (3 - 2 * t);
}

/// Linear interpolation between the tables of the two amounts around `amount` (grid `first`, `first + step`, …).
struct TableBlend
{
    const float *lower = nullptr;
    const float *upper = nullptr;
    float fraction = 0;
};

TableBlend blendTables(const float *tables, int count, int size, double first, double step, double amount)
{
    const double position = clampIndex((amount - first) / step, 0.0, double(count - 1));
    const int index = std::min(count - 2, int(position));
    return {tables + size_t(index) * size_t(size), tables + size_t(index + 1) * size_t(size), float(position - index)};
}

/// One value of a highlight/shadow table: out = F(sqrt(max), c / max), bilinear.
float toneLookup(const float *table, float c, float sqrtMax, float maxValue)
{
    constexpr int n = fitted::toneSize;
    const float gm = clamp01(sqrtMax) * (n - 1);
    const float r = (maxValue > 1e-9f ? clamp01(c / maxValue) : 0.0f) * (n - 1);
    const int i0 = std::min(n - 2, int(gm)), j0 = std::min(n - 2, int(r));
    const float fi = gm - float(i0), fj = r - float(j0);
    const auto at = [&](int i, int j) { return table[size_t(i) * n + size_t(j)]; };
    return (at(i0, j0) * (1 - fj) + at(i0, j0 + 1) * fj) * (1 - fi) + (at(i0 + 1, j0) * (1 - fj) + at(i0 + 1, j0 + 1) * fj) * fi;
}

EditRenderer::Pixel toneMap(EditRenderer::Pixel p, const TableBlend &blend)
{
    const float m = std::max({p.r, p.g, p.b});
    const float mc = clamp01(m);
    const float sm = std::sqrt(mc);
    const auto map = [&](float c) {
        const float a = toneLookup(blend.lower, c, sm, mc);
        const float b = toneLookup(blend.upper, c, sm, mc);
        return a + (b - a) * blend.fraction;
    };
    return {map(p.r), map(p.g), map(p.b)};
}

/// T(x, amount) of the vibrance model, bilinear in the 17 × 33 table.
float vibranceT(float x, float amount)
{
    constexpr int na = fitted::vibranceAmounts, nx = fitted::vibranceSamples;
    const float ai = clampIndex((amount + 1) * 0.5f * (na - 1), 0.0f, float(na - 1) - 1e-4f);
    const float xi = clamp01(x) * (nx - 1);
    const int i0 = std::min(na - 2, int(ai)), j0 = std::min(nx - 2, int(xi));
    const float fa = ai - float(i0), fx = xi - float(j0);
    const auto at = [](int i, int j) { return fitted::vibranceCurve[size_t(i) * nx + size_t(j)]; };
    const float v0 = at(i0, j0) * (1 - fx) + at(i0, j0 + 1) * fx;
    const float v1 = at(i0 + 1, j0) * (1 - fx) + at(i0 + 1, j0 + 1) * fx;
    return v0 * (1 - fa) + v1 * fa;
}
} // namespace

EditRenderer::Pixel EditRenderer::colorControls(Pixel p, double contrast, double brightness, double saturation)
{
    // CIColorControls works on linear light: saturation as a mix with Rec. 709 luma, contrast around 0.5, brightness
    // added (measured against the Apple app: exact to the float).
    const Pixel l = toLinear(p);
    const float luma = luma709(l.r, l.g, l.b);
    const float s = float(saturation), c = float(contrast), b = float(brightness);
    const auto apply = [&](float v) { return ((luma + (v - luma) * s) - 0.5f) * c + 0.5f + b; };
    return toSrgb({apply(l.r), apply(l.g), apply(l.b)});
}

EditRenderer::Pixel EditRenderer::highlightShadow(Pixel p, double highlights, double shadows)
{
    // CIHighlightShadowAdjust maps each channel by itself and the brightest channel (out = F(c, max), sRGB); F is a
    // table per amount fitted to the Apple app's renders (EditFittedData). Shadows first, then highlights.
    if (shadows != 0)
        p = toneMap(p, blendTables(fitted::shadowTables, 17, fitted::toneSize * fitted::toneSize, -1, 0.125, shadows));
    if (highlights != 1)
        p = toneMap(p, blendTables(fitted::highlightTables, 9, fitted::toneSize * fitted::toneSize, 0, 0.125, highlights));
    return p;
}

EditRenderer::Pixel EditRenderer::vibrance(Pixel p, double amount)
{
    // CIVibrance, as measured: in linear light every channel moves away from the channels' mean m by one factor k.
    // k keeps the colour inside 0…1 softly: k = min(T(x)/x, T(y)/y) with x = (m − min)/m, y = (max − m)/(1 − m) and
    // T a fitted response over (amount, x). Skin tones (a wedge in the chroma plane) get a smaller amount.
    const Pixel l = toLinear(p);
    const float m = (l.r + l.g + l.b) / 3;
    const float mn = std::min({l.r, l.g, l.b}), mx = std::max({l.r, l.g, l.b});
    if (m <= 1e-6f || mx - mn <= 1e-7f || m >= 1)
        return p;
    const float dr = (l.r - m) / m, dg = (l.g - m) / m, db = (l.b - m) / m;
    const float u = dr - (dg + db) / 2, v = (dg - db) * 0.8660254f;
    const float x = std::clamp((m - mn) / m, 1e-6f, 1.0f);
    const float y = std::clamp((mx - m) / (1 - m), 1e-6f, 1.0f);
    const float *s = fitted::vibranceSkin;
    float skin = s[0] * std::clamp(std::hypot(u, v) * s[1], 0.0f, 1.0f);
    for (int i = 0; i < 2; ++i) {
        const float angle = s[2 + 3 * i], offset = s[3 + 3 * i], soft = std::abs(s[4 + 3 * i]);
        skin *= smoothStep((u * std::cos(angle) + v * std::sin(angle) - offset) / soft + 0.5f);
    }
    skin *= 1 - smoothStep((x - s[8]) / std::abs(s[9]) + 0.5f);
    skin *= 1 - smoothStep((std::max({p.r, p.g, p.b}) - s[10]) / std::abs(s[11]) + 0.5f);
    const float a = float(amount) * (1 - skin);
    const float k = std::min(vibranceT(x, a) / x, vibranceT(y, a) / y);
    return toSrgb({m + k * (l.r - m), m + k * (l.g - m), m + k * (l.b - m)});
}

namespace {
/// Chromaticity (x, y) of a white of `temperature` K on the Planckian locus (Kim et al. 2002), moved across the locus
/// by `tint` (CIE 1960 uv; positive = magenta, 1/3000 per unit as DNG).
std::array<double, 2> whitePoint(double temperature, double tint)
{
    const auto locus = [](double t) -> std::array<double, 2> {
        t = std::clamp(t, 1667.0, 25000.0);
        const double t2 = t * t, t3 = t2 * t;
        const double x = t <= 4000 ? -0.2661239e9 / t3 - 0.2343589e6 / t2 + 0.8776956e3 / t + 0.179910
                                   : -3.0258469e9 / t3 + 2.1070379e6 / t2 + 0.2226347e3 / t + 0.240390;
        const double x2 = x * x, x3 = x2 * x;
        double y;
        if (t <= 2222)
            y = -1.1063814 * x3 - 1.34811020 * x2 + 2.18555832 * x - 0.20219683;
        else if (t <= 4000)
            y = -0.9549476 * x3 - 1.37418593 * x2 + 2.09137015 * x - 0.16748867;
        else
            y = 3.0817580 * x3 - 5.87338670 * x2 + 3.75112997 * x - 0.37001483;
        return {x, y};
    };
    const auto toUv = [](std::array<double, 2> xy) -> std::array<double, 2> {
        const double d = -2 * xy[0] + 12 * xy[1] + 3;
        return {4 * xy[0] / d, 6 * xy[1] / d};
    };
    auto uv = toUv(locus(temperature));
    if (tint != 0) {
        const auto a = toUv(locus(temperature - 50));
        const auto b = toUv(locus(temperature + 50));
        double nu = -(b[1] - a[1]);
        double nv = b[0] - a[0];
        const double length = std::hypot(nu, nv);
        if (length > 0) {
            nu /= length;
            nv /= length;
            if (nv < 0) {
                nu = -nu;
                nv = -nv;
            }
            // +v is green. As CITemperatureAndTint measures: a positive target tint renders greener (the neutral
            // assumed magenta is corrected).
            const double offset = tint / 3000.0;
            uv[0] += nu * offset;
            uv[1] += nv * offset;
        }
    }
    const double d = 2 * uv[0] - 8 * uv[1] + 4;
    return {3 * uv[0] / d, 2 * uv[1] / d};
}

using Matrix = std::array<double, 9>;

Matrix multiply(const Matrix &a, const Matrix &b)
{
    Matrix r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                r[size_t(i * 3 + j)] += a[size_t(i * 3 + k)] * b[size_t(k * 3 + j)];
    return r;
}

std::array<double, 3> apply(const Matrix &m, const std::array<double, 3> &v)
{
    return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
            m[6] * v[0] + m[7] * v[1] + m[8] * v[2]};
}

Matrix inverse(const Matrix &m)
{
    const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
    const double i = 1 / det;
    return {(m[4] * m[8] - m[5] * m[7]) * i, (m[2] * m[7] - m[1] * m[8]) * i, (m[1] * m[5] - m[2] * m[4]) * i,
            (m[5] * m[6] - m[3] * m[8]) * i, (m[0] * m[8] - m[2] * m[6]) * i, (m[2] * m[3] - m[0] * m[5]) * i,
            (m[3] * m[7] - m[4] * m[6]) * i, (m[1] * m[6] - m[0] * m[7]) * i, (m[0] * m[4] - m[1] * m[3]) * i};
}

constexpr Matrix rgbToXyz{0.4124564, 0.3575761, 0.1804375, 0.2126729, 0.7151522, 0.0721750, 0.0193339, 0.1191920, 0.9503041};
constexpr Matrix bradford{0.8951, 0.2664, -0.1614, -0.7502, 1.7135, 0.0367, 0.0389, -0.0685, 1.0296};
} // namespace

std::array<double, 9> EditRenderer::whiteBalanceMatrix(double neutralTemperature, double neutralTint, double targetTemperature,
                                                       double targetTint)
{
    const auto lms = [](std::array<double, 2> xy) { return apply(bradford, {xy[0] / xy[1], 1.0, (1 - xy[0] - xy[1]) / xy[1]}); };
    const auto from = lms(whitePoint(neutralTemperature, neutralTint));
    const auto to = lms(whitePoint(targetTemperature, targetTint));
    const Matrix scale{to[0] / from[0], 0, 0, 0, to[1] / from[1], 0, 0, 0, to[2] / from[2]};
    // xyz→rgb · B⁻¹ · scale · B · rgb→xyz
    return multiply(inverse(rgbToXyz), multiply(inverse(bradford), multiply(scale, multiply(bradford, rgbToXyz))));
}

EditRenderer::Pixel EditRenderer::temperatureTint(Pixel p, double neutralTemperature, double neutralTint,
                                                  double targetTemperature, double targetTint)
{
    const auto m = whiteBalanceMatrix(neutralTemperature, neutralTint, targetTemperature, targetTint);
    const auto out = apply(m, {srgbToLinear(p.r), srgbToLinear(p.g), srgbToLinear(p.b)});
    return {linearToSrgb(float(out[0])), linearToSrgb(float(out[1])), linearToSrgb(float(out[2]))};
}

EditRenderer::Pixel EditRenderer::filter(Pixel p, Filter filter)
{
    // The CIPhotoEffect looks as 11³ tables fitted to the Apple app's renders (EditFittedData), trilinear on sRGB.
    if (filter == Filter::None)
        return p;
    constexpr int n = fitted::lutSize;
    const float *lut = fitted::filterLuts + size_t(int(filter) - 1) * n * n * n * 3;
    const float fr = clamp01(p.r) * (n - 1), fg = clamp01(p.g) * (n - 1), fb = clamp01(p.b) * (n - 1);
    const int r0 = std::min(n - 2, int(fr)), g0 = std::min(n - 2, int(fg)), b0 = std::min(n - 2, int(fb));
    const float tr = fr - float(r0), tg = fg - float(g0), tb = fb - float(b0);
    std::array<float, 3> out{};
    for (int c = 0; c < 3; ++c) {
        const auto at = [&](int r, int g, int b) { return lut[((size_t(b) * n + size_t(g)) * n + size_t(r)) * 3 + size_t(c)]; };
        const float c00 = at(r0, g0, b0) * (1 - tr) + at(r0 + 1, g0, b0) * tr;
        const float c10 = at(r0, g0 + 1, b0) * (1 - tr) + at(r0 + 1, g0 + 1, b0) * tr;
        const float c01 = at(r0, g0, b0 + 1) * (1 - tr) + at(r0 + 1, g0, b0 + 1) * tr;
        const float c11 = at(r0, g0 + 1, b0 + 1) * (1 - tr) + at(r0 + 1, g0 + 1, b0 + 1) * tr;
        out[size_t(c)] = (c00 * (1 - tg) + c10 * tg) * (1 - tb) + (c01 * (1 - tg) + c11 * tg) * tb;
    }
    return {out[0], out[1], out[2]};
}

double EditRenderer::vignetteFactor(double rho, double intensity)
{
    // CIVignette (radius 2): linear light × base(rho)^intensity, base measured (EditFittedData), 0 from rho = 2 on.
    constexpr int n = fitted::vignetteSamples;
    const double position = clampIndex(rho, 0.0, 2.0) / 2.0 * (n - 1);
    const int index = std::min(n - 2, int(position));
    const double t = position - index;
    const double base = fitted::vignetteProfile[index] * (1 - t) + fitted::vignetteProfile[index + 1] * t;
    return base <= 0 ? 0.0 : std::pow(base, intensity);
}

// MARK: - Steps

void EditRenderer::applyAdjustments(FloatImage &image, const Adjustments &a, bool sharpen)
{
    const bool exposure = a.exposure != 0;
    const bool controls = a.contrast != 1 || a.brightness != 0 || a.saturation != 1;
    const bool tones = a.highlights != 1 || a.shadows != 0;
    const bool vib = a.vibrance != 0;
    const bool balance = a.warmth != 0 || a.tint != 0;
    if (exposure || controls || tones || vib || balance) {
        const float factor = float(std::exp2(a.exposure));
        const auto m = whiteBalanceMatrix(6500, 0, 6500 - a.warmth * 2000, a.tint * 50);
        const std::array<float, 9> mf{float(m[0]), float(m[1]), float(m[2]), float(m[3]), float(m[4]),
                                      float(m[5]), float(m[6]), float(m[7]), float(m[8])};
        parallelRows(image.height, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                float *px = image.pixel(0, y);
                for (int x = 0; x < image.width; ++x, px += 3) {
                    Pixel p{px[0], px[1], px[2]};
                    if (exposure)
                        p = {linearToSrgb(srgbToLinear(p.r) * factor), linearToSrgb(srgbToLinear(p.g) * factor),
                             linearToSrgb(srgbToLinear(p.b) * factor)};
                    if (controls)
                        p = colorControls(p, a.contrast, a.brightness, a.saturation);
                    if (tones)
                        p = highlightShadow(p, a.highlights, a.shadows);
                    if (vib)
                        p = vibrance(p, a.vibrance);
                    if (balance) {
                        const float lr = srgbToLinear(p.r), lg = srgbToLinear(p.g), lb = srgbToLinear(p.b);
                        p = {linearToSrgb(mf[0] * lr + mf[1] * lg + mf[2] * lb), linearToSrgb(mf[3] * lr + mf[4] * lg + mf[5] * lb),
                             linearToSrgb(mf[6] * lr + mf[7] * lg + mf[8] * lb)};
                    }
                    px[0] = p.r;
                    px[1] = p.g;
                    px[2] = p.b;
                }
            }
        });
    }
    if (sharpen && a.sharpness > 0)
        applySharpness(image, a.sharpness);
}

void EditRenderer::applyCurves(FloatImage &image, const ToneCurves &curves)
{
    if (curves.isIdentity())
        return;
    const auto table = curves.table();
    constexpr int size = ToneCurves::tableSize;
    parallelRows(image.height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float *px = image.pixel(0, y);
            for (int i = 0; i < image.width * 3; ++i) {
                const int channel = i % 3;
                const float position = clamp01(px[i]) * (size - 1);
                const int lower = std::min(size - 1, int(position));
                const int upper = std::min(size - 1, lower + 1);
                const float fraction = position - float(lower);
                const float a = table[size_t(lower) * 3 + size_t(channel)];
                const float b = table[size_t(upper) * 3 + size_t(channel)];
                px[i] = a + (b - a) * fraction;
            }
        }
    });
}

void EditRenderer::applyColorMixer(FloatImage &image, const ColorMixer &mixer)
{
    if (mixer.isIdentity())
        return;
    const auto cube = mixer.cube();
    constexpr int n = ColorMixer::cubeSize;
    parallelRows(image.height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float *px = image.pixel(0, y);
            for (int x = 0; x < image.width; ++x, px += 3) {
                // Trilinear interpolation in the 32³ table, as CIColorCubeWithColorSpace.
                const float fr = clamp01(px[0]) * (n - 1), fg = clamp01(px[1]) * (n - 1), fb = clamp01(px[2]) * (n - 1);
                const int r0 = std::min(n - 2, int(fr)), g0 = std::min(n - 2, int(fg)), b0 = std::min(n - 2, int(fb));
                const float tr = fr - float(r0), tg = fg - float(g0), tb = fb - float(b0);
                std::array<float, 3> out{};
                for (int c = 0; c < 3; ++c) {
                    const auto at = [&](int r, int g, int b) {
                        return cube[((size_t(b) * n + size_t(g)) * n + size_t(r)) * 3 + size_t(c)];
                    };
                    const float c00 = at(r0, g0, b0) * (1 - tr) + at(r0 + 1, g0, b0) * tr;
                    const float c10 = at(r0, g0 + 1, b0) * (1 - tr) + at(r0 + 1, g0 + 1, b0) * tr;
                    const float c01 = at(r0, g0, b0 + 1) * (1 - tr) + at(r0 + 1, g0, b0 + 1) * tr;
                    const float c11 = at(r0, g0 + 1, b0 + 1) * (1 - tr) + at(r0 + 1, g0 + 1, b0 + 1) * tr;
                    const float c0 = c00 * (1 - tg) + c10 * tg;
                    const float c1 = c01 * (1 - tg) + c11 * tg;
                    out[size_t(c)] = c0 * (1 - tb) + c1 * tb;
                }
                px[0] = out[0];
                px[1] = out[1];
                px[2] = out[2];
            }
        }
    });
}

void EditRenderer::applyFilter(FloatImage &image, Filter f)
{
    if (f == Filter::None)
        return;
    parallelRows(image.height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float *px = image.pixel(0, y);
            for (int x = 0; x < image.width; ++x, px += 3) {
                const auto p = filter({px[0], px[1], px[2]}, f);
                px[0] = p.r;
                px[1] = p.g;
                px[2] = p.b;
            }
        }
    });
}

void EditRenderer::applySharpness(FloatImage &image, double sharpness)
{
    if (sharpness <= 0)
        return;
    // CISharpenLuminance as measured: an unsharp mask of every channel in linear light, Gaussian σ 1.70 px,
    // out = c + sharpness × (c − blur(c)).
    FloatImage linear = image;
    for (float &v : linear.rgb)
        v = srgbToLinear(v);
    FloatImage blurred = linear;
    // Core Image's kernel reaches 4 σ (measured: a shorter one leaves visible differences at strong edges).
    blurChannels(blurred.rgb, blurred.width, blurred.height, 3, sharpenSigma, 4);
    const float amount = float(sharpness);
    parallelRows(image.height, [&](int y0, int y1) {
        for (size_t i = size_t(y0) * size_t(image.width) * 3; i < size_t(y1) * size_t(image.width) * 3; ++i)
            image.rgb[i] = linearToSrgb(linear.rgb[i] + amount * (linear.rgb[i] - blurred.rgb[i]));
    });
}

void EditRenderer::applyVignette(FloatImage &image, double intensity)
{
    if (intensity <= 0)
        return;
    const double cx = image.width / 2.0, cy = image.height / 2.0;
    const double half = std::min(image.width, image.height) / 2.0;
    parallelRows(image.height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float *px = image.pixel(0, y);
            for (int x = 0; x < image.width; ++x, px += 3) {
                const float f = float(vignetteFactor(std::hypot(x + 0.5 - cx, y + 0.5 - cy) / half, intensity));
                for (int c = 0; c < 3; ++c)
                    px[c] = linearToSrgb(srgbToLinear(px[c]) * f);
            }
        }
    });
}

void EditRenderer::applyNoiseReduction(FloatImage &image, double luminance, double color)
{
    const int longEdge = std::max(image.width, image.height);
    if (longEdge <= 0)
        return;
    if (color > 0) {
        const double radius = std::min(1.0, color) * 0.0025 * longEdge;
        if (radius >= 0.5) {
            // Core Image blurs linear light.
            FloatImage blurred = image;
            for (float &v : blurred.rgb)
                v = srgbToLinear(v);
            gaussianBlur(blurred, radius);
            // CIColorBlendMode (W3C "color") in linear light: hue and saturation of the blurred picture, luminosity
            // of the original.
            parallelRows(image.height, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    float *px = image.pixel(0, y);
                    const float *bl = blurred.pixel(0, y);
                    for (int x = 0; x < image.width; ++x, px += 3, bl += 3) {
                        const auto lum = [](float r, float g, float b) { return 0.3f * r + 0.59f * g + 0.11f * b; };
                        const float pr = srgbToLinear(px[0]), pg = srgbToLinear(px[1]), pb = srgbToLinear(px[2]);
                        const float br = bl[0], bg = bl[1], bb = bl[2];
                        const float d = lum(pr, pg, pb) - lum(br, bg, bb);
                        float c[3] = {br + d, bg + d, bb + d};
                        const float cl = lum(c[0], c[1], c[2]);
                        const float n = std::min({c[0], c[1], c[2]});
                        const float m = std::max({c[0], c[1], c[2]});
                        for (float &v : c) {
                            if (n < 0 && cl - n > 1e-6f)
                                v = cl + (v - cl) * cl / (cl - n);
                            if (m > 1 && m - cl > 1e-6f)
                                v = cl + (v - cl) * (1 - cl) / (m - cl);
                        }
                        px[0] = linearToSrgb(c[0]);
                        px[1] = linearToSrgb(c[1]);
                        px[2] = linearToSrgb(c[2]);
                    }
                }
            });
        }
    }
    if (luminance > 0) {
        const double n = std::min(1.0, luminance);
        denoiseLuminance(image, n * 0.06, 0.6 - n * 0.3);
    }
}

void EditRenderer::denoiseLuminance(FloatImage &image, double noiseLevel, double sharpness)
{
    // CINoiseReduction as measured against the Apple app: in linear light every channel is blurred over 5 × 5
    // (Gaussian σ 1.3). Where the detail (picture minus blur, the mean of the channels' absolute values) is below the
    // noise level the blur is kept; above it the detail comes back sharpened by 1 + sharpness, with a soft step from
    // 1.04 × level − 0.024 to 1.04 × level.
    if (noiseLevel <= 0 || image.isNull())
        return;
    const float t1 = float(1.0405 * noiseLevel), t0 = std::max(0.0f, t1 - 0.0238f);
    const float gain = float(1 + sharpness);
    const int w = image.width, h = image.height;
    FloatImage linear = image;
    for (float &v : linear.rgb)
        v = srgbToLinear(v);
    static const std::array<float, 5> kernel = [] {
        std::array<float, 5> k{};
        float sum = 0;
        for (int i = -2; i <= 2; ++i)
            sum += k[size_t(i + 2)] = std::exp(-float(i * i) / (2 * 1.3f * 1.3f));
        for (float &v : k)
            v /= sum;
        return k;
    }();
    FloatImage temp(w, h), blurred(w, h);
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c) {
                    float sum = 0;
                    for (int k = -2; k <= 2; ++k)
                        sum += kernel[size_t(k + 2)] * linear.pixel(std::clamp(x + k, 0, w - 1), y)[c];
                    temp.pixel(x, y)[c] = sum;
                }
    });
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c) {
                    float sum = 0;
                    for (int k = -2; k <= 2; ++k)
                        sum += kernel[size_t(k + 2)] * temp.pixel(x, std::clamp(y + k, 0, h - 1))[c];
                    blurred.pixel(x, y)[c] = sum;
                }
    });
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                const float *l = linear.pixel(x, y);
                const float *b = blurred.pixel(x, y);
                const float detail = (std::abs(l[0] - b[0]) + std::abs(l[1] - b[1]) + std::abs(l[2] - b[2])) / 3;
                const float keep = (t1 > t0 ? smoothStep((detail - t0) / (t1 - t0)) : (detail >= t1 ? 1.0f : 0.0f)) * gain;
                float *out = image.pixel(x, y);
                for (int c = 0; c < 3; ++c)
                    out[c] = linearToSrgb(b[c] + keep * (l[c] - b[c]));
            }
        }
    });
}

void EditRenderer::applyAutoEnhance(FloatImage &image)
{
    if (image.isNull())
        return;
    // Statistics on a small copy, so a tile and the full photo get the same correction.
    const double scale = std::min(1.0, 256.0 / std::max(image.width, image.height));
    const FloatImage small = image.scaled(int(std::round(image.width * scale)), int(std::round(image.height * scale)));
    std::array<int, 256> histogram{};
    double saturationSum = 0, lumaSum = 0;
    const size_t count = size_t(small.width) * size_t(small.height);
    for (size_t i = 0; i < count; ++i) {
        const float r = clamp01(small.rgb[i * 3]), g = clamp01(small.rgb[i * 3 + 1]), b = clamp01(small.rgb[i * 3 + 2]);
        const float y = luma709(r, g, b);
        ++histogram[size_t(std::clamp(int(y * 255 + 0.5f), 0, 255))];
        lumaSum += y;
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
        saturationSum += mx > 1e-5f ? (mx - mn) / mx : 0;
    }
    const auto percentile = [&](double fraction) {
        const double wanted = fraction * double(count);
        double seen = 0;
        for (int i = 0; i < 256; ++i) {
            seen += histogram[size_t(i)];
            if (seen >= wanted)
                return i / 255.0;
        }
        return 1.0;
    };
    const double black = std::min(0.1, percentile(0.005));
    const double white = std::max(0.85, percentile(0.995));
    // Levels, never stretched by more than a third.
    double low = black * 0.8, high = 1 - (1 - white) * 0.8;
    if (high - low < 0.75) {
        const double mid = (high + low) / 2;
        low = mid - 0.375;
        high = mid + 0.375;
    }
    const double mean = (lumaSum / double(count) - low) / (high - low);
    const double shadows = mean < 0.42 ? std::min(0.45, (0.42 - mean) * 1.6) : 0;
    const double vibranceAmount = saturationSum / double(count) < 0.3 ? 0.18 : 0.08;
    const float lo = float(low), range = float(high - low);
    parallelRows(image.height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float *px = image.pixel(0, y);
            for (int x = 0; x < image.width; ++x, px += 3) {
                Pixel p{(px[0] - lo) / range, (px[1] - lo) / range, (px[2] - lo) / range};
                if (shadows > 0)
                    p = highlightShadow(p, 1, shadows);
                p = vibrance(p, vibranceAmount);
                px[0] = p.r;
                px[1] = p.g;
                px[2] = p.b;
            }
        }
    });
}

void EditRenderer::applyRawApproximation(FloatImage &image, const RawAdjustments &raw)
{
    Adjustments a;
    a.exposure = raw.exposure;
    applyAdjustments(image, a, false);
    if (raw.temperature || raw.tint) {
        // A higher temperature renders warmer, as RAW developers do; the camera's white balance is assumed at 5500 K.
        constexpr double shot = 5500;
        const auto m = whiteBalanceMatrix(6500, 0, 6500 - (raw.temperature.value_or(shot) - shot), raw.tint.value_or(0));
        parallelRows(image.height, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                float *px = image.pixel(0, y);
                for (int x = 0; x < image.width; ++x, px += 3) {
                    const auto out = apply(m, {srgbToLinear(px[0]), srgbToLinear(px[1]), srgbToLinear(px[2])});
                    for (int c = 0; c < 3; ++c)
                        px[c] = linearToSrgb(float(out[size_t(c)]));
                }
            }
        });
    }
    if (raw.highlightRecovery || raw.shadowBoost > 0) {
        Adjustments t;
        t.highlights = raw.highlightRecovery ? 0.75 : 1;
        t.shadows = std::clamp(raw.shadowBoost, 0.0, 1.0) * 0.6;
        applyAdjustments(image, t, false);
    }
    if (raw.noiseReduction && *raw.noiseReduction > 0)
        denoiseLuminance(image, std::min(1.0, *raw.noiseReduction) * 0.04, 0.4);
    if (raw.colorNoiseReduction && *raw.colorNoiseReduction > 0)
        applyNoiseReduction(image, 0, *raw.colorNoiseReduction);
}

// MARK: - Masks

std::optional<GrayImage> EditRenderer::skyMask(const FloatImage &source)
{
    if (source.isNull())
        return std::nullopt;
    // The work picture as Core Image makes it: scaled in linear light, then back to sRGB.
    const double scale = std::min(1.0, 192.0 / std::max(source.width, source.height));
    FloatImage linear = source;
    for (float &v : linear.rgb)
        v = srgbToLinear(v);
    FloatImage small = linear.scaled(int(std::round(source.width * scale)), int(std::round(source.height * scale)));
    for (float &v : small.rgb)
        v = std::round(clamp01(linearToSrgb(v)) * 255) / 255;
    const int w = small.width, h = small.height;
    std::vector<float> luma(size_t(w) * size_t(h));
    for (size_t i = 0; i < luma.size(); ++i)
        luma[i] = luma601(clamp01(small.rgb[i * 3]), clamp01(small.rgb[i * 3 + 1]), clamp01(small.rgb[i * 3 + 2]));
    const auto L = [&](int x, int y) { return luma[size_t(std::clamp(y, 0, h - 1)) * size_t(w) + size_t(std::clamp(x, 0, w - 1))]; };
    std::vector<uint8_t> candidate(luma.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float gradient = std::abs(L(x + 1, y) - L(x - 1, y)) + std::abs(L(x, y + 1) - L(x, y - 1));
            if (gradient >= 0.07f)
                continue;
            const float *p = small.pixel(x, y);
            const float r = clamp01(p[0]), g = clamp01(p[1]), b = clamp01(p[2]);
            const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
            const float saturation = mx > 0 ? (mx - mn) / mx : 0;
            const double hue = ColorMixer::hsl(r, g, b)[0];
            const bool blue = mx - mn > 1e-5f && hue >= 185 && hue <= 255 && b >= r && mx >= 0.3f;
            const bool overcast = saturation < 0.16f && mx > 0.62f;
            const bool sunset = mx - mn > 1e-5f && (hue <= 50 || hue >= 330) && mx > 0.55f && y < h / 2;
            candidate[size_t(y) * size_t(w) + size_t(x)] = blue || overcast || sunset;
        }
    }
    // Every candidate connected to the top row (4-neighbours, luma steps below 0.05).
    std::vector<uint8_t> sky(luma.size());
    std::vector<int> stack;
    for (int x = 0; x < w; ++x) {
        if (candidate[size_t(x)]) {
            sky[size_t(x)] = 1;
            stack.push_back(x);
        }
    }
    size_t count = stack.size();
    while (!stack.empty()) {
        const int index = stack.back();
        stack.pop_back();
        const int x = index % w, y = index / w;
        const std::array<std::pair<int, int>, 4> neighbours{{{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}}};
        for (const auto &[nx, ny] : neighbours) {
            if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                continue;
            const size_t n = size_t(ny) * size_t(w) + size_t(nx);
            if (sky[n] || !candidate[n] || std::abs(luma[n] - luma[size_t(index)]) >= 0.05f)
                continue;
            sky[n] = 1;
            ++count;
            stack.push_back(int(n));
        }
    }
    if (double(count) < 0.02 * double(luma.size()))
        return std::nullopt;
    // Holes: what is not sky and does not reach the bottom edge through other such pixels lies inside the sky (a
    // textured cloud, a bird) and is sky too (EditMasks.skyMask of the Apple app).
    std::vector<uint8_t> ground(luma.size());
    for (int x = 0; x < w; ++x) {
        const size_t index = size_t(h - 1) * size_t(w) + size_t(x);
        if (!sky[index]) {
            ground[index] = 1;
            stack.push_back(int(index));
        }
    }
    while (!stack.empty()) {
        const int index = stack.back();
        stack.pop_back();
        const int x = index % w, y = index / w;
        const std::array<std::pair<int, int>, 4> neighbours{{{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}}};
        for (const auto &[nx, ny] : neighbours) {
            if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                continue;
            const size_t n = size_t(ny) * size_t(w) + size_t(nx);
            if (sky[n] || ground[n])
                continue;
            ground[n] = 1;
            stack.push_back(int(n));
        }
    }
    for (size_t i = 0; i < sky.size(); ++i)
        if (!ground[i])
            sky[i] = 1;
    // Softened by a 3 × 3 average of the samples inside the picture, in 8-bit steps as the Apple app stores it.
    GrayImage mask{w, h, std::vector<float>(luma.size())};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int sum = 0, samples = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                        continue;
                    ++samples;
                    sum += sky[size_t(ny) * size_t(w) + size_t(nx)] ? 255 : 0;
                }
            }
            mask.values[size_t(y) * size_t(w) + size_t(x)] = float(sum / std::max(1, samples)) / 255.0f;
        }
    }
    return mask;
}

std::optional<GrayImage> DefaultMaskProvider::mask(MaskTarget target, const FloatImage &source)
{
    if (target != MaskTarget::Sky)
        return std::nullopt;
    auto small = EditRenderer::skyMask(source);
    if (!small)
        return std::nullopt;
    return EditRenderer::upsampleMask(*small, source);
}

GrayImage EditRenderer::upsampleMask(const GrayImage &small, const FloatImage &guide)
{
    // Scaled up along the picture's own edges, as CIEdgePreserveUpsampleFilter (spatial σ 3, luma σ 0.15): a joint
    // bilateral upsampling, each pixel a weighted mean of the small mask around it, weighted by distance and by how
    // close the small picture's luma there is to the pixel's own.
    if (small.width == guide.width && small.height == guide.height)
        return small;
    const int w = guide.width, h = guide.height, sw = small.width, sh = small.height;
    std::vector<float> fullLuma(size_t(w) * size_t(h));
    for (size_t i = 0; i < fullLuma.size(); ++i)
        fullLuma[i] = luma709(clamp01(guide.rgb[i * 3]), clamp01(guide.rgb[i * 3 + 1]), clamp01(guide.rgb[i * 3 + 2]));
    const GrayImage smallLuma = GrayImage{w, h, fullLuma}.scaled(sw, sh);
    GrayImage out{w, h, std::vector<float>(size_t(w) * size_t(h))};
    constexpr float spatialSigma = 3, lumaSigma = 0.15f;
    constexpr int radius = 2;
    const float sx = float(sw) / float(w), sy = float(sh) / float(h);
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float cy = (float(y) + 0.5f) * sy - 0.5f;
            for (int x = 0; x < w; ++x) {
                const float cx = (float(x) + 0.5f) * sx - 0.5f;
                const float own = fullLuma[size_t(y) * size_t(w) + size_t(x)];
                float sum = 0, weights = 0;
                for (int j = int(std::floor(cy)) - radius + 1; j <= int(std::floor(cy)) + radius; ++j) {
                    const int jj = std::clamp(j, 0, sh - 1);
                    for (int i = int(std::floor(cx)) - radius + 1; i <= int(std::floor(cx)) + radius; ++i) {
                        const int ii = std::clamp(i, 0, sw - 1);
                        const float dx = float(i) - cx, dy = float(j) - cy;
                        const float dl = smallLuma.values[size_t(jj) * size_t(sw) + size_t(ii)] - own;
                        const float wgt = std::exp(-(dx * dx + dy * dy) / (2 * spatialSigma * spatialSigma) -
                                                   dl * dl / (2 * lumaSigma * lumaSigma));
                        sum += wgt * small.values[size_t(jj) * size_t(sw) + size_t(ii)];
                        weights += wgt;
                    }
                }
                out.values[size_t(y) * size_t(w) + size_t(x)] = weights > 0 ? sum / weights : 0;
            }
        }
    });
    return out;
}

std::shared_ptr<MaskProvider> DefaultMaskProvider::shared()
{
    // edit2: the platform's provider (Windows AI segmentation where it exists, EditMaskProviders).
    return platformMaskProvider();
}

void EditRenderer::applyMasks(FloatImage &image, const std::vector<MaskAdjustment> &masks, const FloatImage &source,
                              MaskProvider *provider)
{
    if (!provider)
        return;
    for (const auto &mask : masks) {
        if (mask.isIdentity())
            continue;
        std::optional<GrayImage> found;
        bool invert = mask.inverted;
        if (mask.target == MaskTarget::Background) {
            if (!provider->canFind(MaskTarget::Subject))
                continue;
            found = provider->mask(MaskTarget::Subject, source);
            invert = !invert;
            if (!found) // No subject: the background is the whole picture.
                found = GrayImage{source.width, source.height, std::vector<float>(size_t(source.width) * size_t(source.height), 0.0f)};
        } else {
            found = provider->mask(mask.target, source);
        }
        if (!found)
            continue;
        GrayImage m = found->width == image.width && found->height == image.height ? *found : found->scaled(image.width, image.height);
        FloatImage adjusted = image;
        applyAdjustments(adjusted, mask.adjustments, true);
        for (size_t i = 0; i < m.values.size(); ++i) {
            const float a = invert ? 1 - m.values[i] : m.values[i];
            // CIBlendWithRedMask mixes linear light.
            for (int c = 0; c < 3; ++c) {
                float &v = image.rgb[i * 3 + size_t(c)];
                v = linearToSrgb(a * srgbToLinear(adjusted.rgb[i * 3 + size_t(c)]) + (1 - a) * srgbToLinear(v));
            }
        }
    }
}

// MARK: - Removed objects

FloatImage EditRenderer::pushPullFill(const FloatImage &image, const std::vector<uint8_t> &holes)
{
    // Ported from photos-apple: PhotosMedia/Editing/Inpainting.swift (DiffusionFill).
    const int n = image.width;
    struct Level
    {
        std::vector<float> weights;
        std::vector<float> colours;
        int size;
    };
    std::vector<Level> levels;
    {
        Level base{std::vector<float>(size_t(n) * size_t(n), 0.0f), std::vector<float>(size_t(n) * size_t(n) * 3, 0.0f), n};
        for (size_t i = 0; i < size_t(n) * size_t(n); ++i) {
            if (holes[i] == 0) {
                base.weights[i] = 1;
                for (int c = 0; c < 3; ++c)
                    base.colours[i * 3 + size_t(c)] = image.rgb[i * 3 + size_t(c)];
            }
        }
        levels.push_back(std::move(base));
    }
    // Push: sums of 2 × 2 blocks up to one pixel.
    while (levels.back().size > 1) {
        const Level &last = levels.back();
        const int size = (last.size + 1) / 2;
        Level next{std::vector<float>(size_t(size) * size_t(size), 0.0f), std::vector<float>(size_t(size) * size_t(size) * 3, 0.0f), size};
        for (int y = 0; y < last.size; ++y) {
            for (int x = 0; x < last.size; ++x) {
                const size_t from = size_t(y) * size_t(last.size) + size_t(x);
                const size_t to = size_t(y / 2) * size_t(size) + size_t(x / 2);
                next.weights[to] += last.weights[from];
                for (int c = 0; c < 3; ++c)
                    next.colours[to * 3 + size_t(c)] += last.colours[from * 3 + size_t(c)];
            }
        }
        levels.push_back(std::move(next));
    }
    // Pull: each level's own colour where it has one, the coarser level's (smoothly scaled) elsewhere.
    std::vector<float> coarse(3, 0.0f);
    int coarseSize = 1;
    for (auto it = levels.rbegin(); it != levels.rend(); ++it) {
        const Level &level = *it;
        std::vector<float> result(size_t(level.size) * size_t(level.size) * 3);
        for (int y = 0; y < level.size; ++y) {
            for (int x = 0; x < level.size; ++x) {
                const size_t index = size_t(y) * size_t(level.size) + size_t(x);
                const float weight = level.weights[index];
                const float confidence = std::min(1.0f, weight);
                // Bilinear sample of the coarser level, clamped at the edges.
                const float fx = std::clamp((float(x) + 0.5f) / 2 - 0.5f, 0.0f, float(coarseSize - 1));
                const float fy = std::clamp((float(y) + 0.5f) / 2 - 0.5f, 0.0f, float(coarseSize - 1));
                const int x0 = int(fx), y0 = int(fy);
                const int x1 = std::min(coarseSize - 1, x0 + 1), y1 = std::min(coarseSize - 1, y0 + 1);
                const float tx = fx - float(x0), ty = fy - float(y0);
                for (int c = 0; c < 3; ++c) {
                    const auto at = [&](int xx, int yy) { return coarse[(size_t(yy) * size_t(coarseSize) + size_t(xx)) * 3 + size_t(c)]; };
                    const float up = (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) + (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
                    const float own = weight > 0 ? level.colours[index * 3 + size_t(c)] / weight : 0;
                    result[index * 3 + size_t(c)] = confidence * own + (1 - confidence) * up;
                }
            }
        }
        coarse = std::move(result);
        coarseSize = level.size;
    }
    FloatImage output = image;
    for (size_t i = 0; i < size_t(n) * size_t(n); ++i) {
        if (holes[i] != 0) {
            for (int c = 0; c < 3; ++c)
                output.rgb[i * 3 + size_t(c)] = coarse[i * 3 + size_t(c)];
        }
    }
    return output;
}

namespace {
struct PixelRect
{
    double x = 0, y = 0, w = 0, h = 0;
    bool isEmpty() const { return w <= 0 || h <= 0; }
    double maxX() const { return x + w; }
    double maxY() const { return y + h; }
    PixelRect united(const PixelRect &o) const
    {
        const double nx = std::min(x, o.x), ny = std::min(y, o.y);
        return {nx, ny, std::max(maxX(), o.maxX()) - nx, std::max(maxY(), o.maxY()) - ny};
    }
    PixelRect intersected(const PixelRect &o) const
    {
        const double nx = std::max(x, o.x), ny = std::max(y, o.y);
        return {nx, ny, std::min(maxX(), o.maxX()) - nx, std::min(maxY(), o.maxY()) - ny};
    }
    bool intersects(const PixelRect &o) const { return !intersected(o).isEmpty(); }
};

std::optional<PixelRect> pixelBounds(const RetouchStroke &stroke, int width, int height)
{
    const auto b = stroke.bounds(QSizeF(width, height));
    if (!b)
        return std::nullopt;
    const PixelRect rect{(*b)[0] * width, (*b)[1] * height, (*b)[2] * width, (*b)[3] * height};
    const auto visible = rect.intersected({0, 0, double(width), double(height)});
    if (visible.isEmpty())
        return std::nullopt;
    return visible;
}

/// One stroke as a side × side mask of the window (`toSquare` maps picture pixels into it), cut at half; `growth` is
/// how far it is to be grown (in the window's pixels).
std::vector<uint8_t> strokeMask(const RetouchStroke &stroke, int width, int height, const QTransform &toSquare,
                                int side, double scale, double *growth)
{
    QImage canvas(side, side, QImage::Format_Grayscale8);
    canvas.fill(0);
    {
        QPainter painter(&canvas);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.setTransform(toSquare);
        const double shortSide = std::min(width, height);
        if (stroke.kind == RetouchStroke::Kind::Brush) {
            const double radius = stroke.radius * shortSide;
            painter.setBrush(Qt::white);
            if (stroke.points.size() == 1) {
                painter.setPen(Qt::NoPen);
                const QPointF center(stroke.points[0].x * width, stroke.points[0].y * height);
                painter.drawEllipse(center, radius, radius);
            } else {
                QPen pen(Qt::white, radius * 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                painter.setPen(pen);
                painter.setBrush(Qt::NoBrush);
                QPainterPath path;
                path.moveTo(stroke.points[0].x * width, stroke.points[0].y * height);
                for (size_t i = 1; i < stroke.points.size(); ++i)
                    path.lineTo(stroke.points[i].x * width, stroke.points[i].y * height);
                painter.drawPath(path);
            }
        } else {
            const auto cells = stroke.cells();
            QImage bitmap(stroke.width, stroke.height, QImage::Format_Grayscale8);
            for (int y = 0; y < stroke.height; ++y)
                std::copy_n(cells.data() + size_t(y) * size_t(stroke.width), stroke.width, bitmap.scanLine(y));
            painter.drawImage(QRectF(0, 0, width, height), bitmap);
        }
    }
    std::vector<uint8_t> mask(size_t(side) * size_t(side));
    for (int y = 0; y < side; ++y) {
        const uchar *line = canvas.constScanLine(y);
        for (int x = 0; x < side; ++x)
            mask[size_t(y) * size_t(side) + size_t(x)] = line[x] >= 128 ? 255 : 0;
    }
    // Every stroke grows by 4 of the fill's pixels, an area at least by its `grow`.
    *growth = 4;
    if (stroke.kind == RetouchStroke::Kind::Area)
        *growth = std::max(*growth, stroke.grow * std::min(width, height) * scale);
    return mask;
}
} // namespace

void EditRenderer::applyRetouch(FloatImage &image, const std::vector<RetouchStroke> &strokes)
{
    constexpr int side = 512;
    const int width = image.width, height = image.height;
    if (strokes.empty() || width < 2 || height < 2)
        return;
    // At most as many strokes as a recipe renders; each stroke's bounds once (an area's bounds decode its bitmap).
    const size_t count = std::min(strokes.size(), size_t(EditRecipe::maximumStrokes));
    std::vector<std::optional<PixelRect>> strokeBounds(count);
    for (size_t index = 0; index < count; ++index)
        strokeBounds[index] = pixelBounds(strokes[index], width, height);
    for (size_t index = 0; index < count; ++index) {
        const auto &own = strokeBounds[index];
        if (!own)
            continue;
        const PixelRect near{own->x - own->w / 4 - 2, own->y - own->h / 4 - 2, own->w * 1.5 + 4, own->h * 1.5 + 4};
        std::vector<const RetouchStroke *> together;
        PixelRect bounds = *own;
        for (size_t e = 0; e < index; ++e) {
            if (const auto &b = strokeBounds[e]; b && b->intersects(near)) {
                together.push_back(&strokes[e]);
                bounds = bounds.united(*b);
            }
        }
        together.push_back(&strokes[index]);
        // The window: twice the strokes' size around them, at least `side` pixels where the picture is that large.
        const double wanted = std::max(std::max(bounds.w, bounds.h) * 2.2, double(side));
        const double ww = std::min(wanted, double(width)), wh = std::min(wanted, double(height));
        const double cx = bounds.x + bounds.w / 2, cy = bounds.y + bounds.h / 2;
        const int wx = int(std::floor(std::clamp(cx - ww / 2, 0.0, width - ww)));
        const int wy = int(std::floor(std::clamp(cy - wh / 2, 0.0, height - wh)));
        const int wr = std::min(width, int(std::ceil(std::clamp(cx - ww / 2, 0.0, width - ww) + ww)));
        const int wb = std::min(height, int(std::ceil(std::clamp(cy - wh / 2, 0.0, height - wh) + wh)));
        const int winW = wr - wx, winH = wb - wy;
        if (winW < 2 || winH < 2)
            continue;
        const double sx = double(side) / winW, sy = double(side) / winH;
        const QTransform toSquare = QTransform::fromTranslate(-wx, -wy) * QTransform::fromScale(sx, sy);

        FloatImage window(winW, winH);
        for (int y = 0; y < winH; ++y)
            std::copy_n(image.pixel(wx, wy + y), size_t(winW) * 3, window.pixel(0, y));
        const FloatImage square = window.scaled(side, side);

        // Strokes that grow alike are grown together: growing the union is the union of the grown strokes (the
        // same pixels), with one distance transform instead of one per stroke.
        std::vector<std::pair<double, std::vector<uint8_t>>> byGrowth;
        for (const auto *stroke : together) {
            double growth = 0;
            const auto mask = strokeMask(*stroke, width, height, toSquare, side, (sx + sy) / 2, &growth);
            auto group =
                std::find_if(byGrowth.begin(), byGrowth.end(), [&](const auto &g) { return g.first == growth; });
            if (group == byGrowth.end()) {
                byGrowth.emplace_back(growth, mask);
                continue;
            }
            for (size_t i = 0; i < mask.size(); ++i)
                group->second[i] = std::max(group->second[i], mask[i]);
        }
        std::vector<uint8_t> holes(size_t(side) * size_t(side), 0);
        for (const auto &[growth, mask] : byGrowth) {
            const auto grown = dilate(mask, side, side, growth);
            for (size_t i = 0; i < holes.size(); ++i)
                holes[i] = std::max(holes[i], grown[i]);
        }
        if (std::none_of(holes.begin(), holes.end(), [](uint8_t v) { return v != 0; }))
            continue;
        const FloatImage filled = pushPullFill(square, holes);
        // Blended in softly: the mask grown by 2 px and blurred (σ 1.5).
        const auto grown = dilate(holes, side, side, 2);
        GrayImage alpha{side, side, std::vector<float>(grown.size())};
        for (size_t i = 0; i < grown.size(); ++i)
            alpha.values[i] = grown[i] ? 1.0f : 0.0f;
        gaussianBlur(alpha, 1.5);
        const FloatImage patch = filled.scaled(winW, winH);
        const GrayImage patchAlpha = alpha.scaled(winW, winH);
        for (int y = 0; y < winH; ++y) {
            float *px = image.pixel(wx, wy + y);
            const float *pp = patch.pixel(0, y);
            for (int x = 0; x < winW; ++x) {
                const float a = patchAlpha.values[size_t(y) * size_t(winW) + size_t(x)];
                if (a <= 0)
                    continue;
                for (int c = 0; c < 3; ++c)
                    px[x * 3 + c] = a * pp[x * 3 + c] + (1 - a) * px[x * 3 + c];
            }
        }
    }
}

// MARK: - Geometry

FloatImage EditRenderer::applyGeometry(const FloatImage &input, const PhotoEdits &edits, bool crops)
{
    FloatImage image = input;
    if (edits.straighten != 0 && !image.isNull()) {
        // As Core Image does it (y up, origin at the picture's bottom left): turned counterclockwise around the origin,
        // the turned picture's bounds rounded out to whole pixels, the largest rectangle of the picture's aspect
        // (s = 1 / (|cos a| + |sin a| × long / short)) centred in them, and the whole pixels that rectangle touches;
        // pixels it covers in part keep that part as alpha.
        const double angle = edits.straighten * pi / 180;
        const double h = image.height;
        const double c = std::cos(angle), sn = std::sin(angle);
        const StraightenFrame frame = straightenFrame(QSize(image.width, image.height), edits.straighten);
        const double left = frame.left, right = frame.right, bottom = frame.bottom, top = frame.top;
        const int x0 = frame.x0, y1 = frame.y0 + frame.height;
        const int ow = frame.width, oh = frame.height;
        FloatImage out(ow, oh);
        const bool hadAlpha = !image.alpha.empty();
        out.alpha.assign(size_t(ow) * size_t(oh), 1.0f);
        const auto coverage = [](double from, double to, double a, double b) {
            return std::clamp(std::min(to, b) - std::max(from, a), 0.0, 1.0);
        };
        parallelRows(oh, [&](int r0, int r1) {
            for (int row = r0; row < r1; ++row) {
                const double py = y1 - row - 0.5; // y up
                const double cy = coverage(y1 - row - 1, y1 - row, bottom, top);
                for (int x = 0; x < ow; ++x) {
                    const double px = x0 + x + 0.5;
                    // Back into the picture (turned by −a), then y down for our rows.
                    const double sx = px * c + py * sn;
                    const double sy = h - (-px * sn + py * c);
                    // Bilinear, transparent outside the picture (the turned picture's corners can reach into the
                    // rectangle by a fraction of a pixel after the rounding).
                    const double fx = sx - 0.5, fy = sy - 0.5;
                    const int ix = int(std::floor(fx)), iy = int(std::floor(fy));
                    const float tx = float(fx - ix), ty = float(fy - iy);
                    float sum[3] = {0, 0, 0};
                    float weight = 0, alphaSum = 0;
                    for (int k = 0; k < 4; ++k) {
                        const int xx = ix + (k & 1), yy = iy + (k >> 1);
                        if (xx < 0 || yy < 0 || xx >= image.width || yy >= image.height)
                            continue;
                        const float wk = ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty);
                        const float ak = hadAlpha ? image.alpha[size_t(yy) * size_t(image.width) + size_t(xx)] : 1.0f;
                        const float *src = image.pixel(xx, yy);
                        for (int ch = 0; ch < 3; ++ch)
                            sum[ch] += src[ch] * wk * ak;
                        weight += wk * ak;
                        alphaSum += wk * ak;
                    }
                    float *o = out.pixel(x, row);
                    for (int ch = 0; ch < 3; ++ch)
                        o[ch] = weight > 1e-6f ? sum[ch] / weight : 0.0f;
                    const float alpha = float(cy * coverage(x0 + x, x0 + x + 1, left, right)) * alphaSum;
                    out.alpha[size_t(row) * size_t(ow) + size_t(x)] = alpha;
                }
            }
        });
        image = std::move(out);
    }
    const int turns = ((edits.rotation % 4) + 4) % 4;
    if (turns != 0 || edits.flipped) {
        // Quarter turns clockwise, then the mirror: output (x, y) reads the source pixel it came from.
        const int w = image.width, h = image.height;
        const int ow = turns % 2 ? h : w, oh = turns % 2 ? w : h;
        FloatImage out(ow, oh);
        const bool hasAlpha = !image.alpha.empty();
        if (hasAlpha)
            out.alpha.resize(size_t(ow) * size_t(oh));
        for (int y = 0; y < oh; ++y) {
            for (int x = 0; x < ow; ++x) {
                const int mx = edits.flipped ? ow - 1 - x : x;
                int sx = mx, sy = y;
                switch (turns) {
                case 1: sx = y; sy = h - 1 - mx; break;
                case 2: sx = w - 1 - mx; sy = h - 1 - y; break;
                case 3: sx = w - 1 - y; sy = mx; break;
                default: break;
                }
                std::copy_n(image.pixel(sx, sy), 3, out.pixel(x, y));
                if (hasAlpha)
                    out.alpha[size_t(y) * size_t(ow) + size_t(x)] = image.alpha[size_t(sy) * size_t(w) + size_t(sx)];
            }
        }
        image = std::move(out);
    }
    if (crops) {
        if (const auto area = cropArea(edits, QSizeF(image.width, image.height))) {
            int l, t, r, b;
            area->pixelRect(image.width, image.height, &l, &t, &r, &b);
            // An empty or inverted rectangle crops nothing (and tells the compiler the row length is not negative).
            if (r <= l || b <= t)
                return image;
            FloatImage out(r - l, b - t);
            const bool hasAlpha = !image.alpha.empty();
            if (hasAlpha)
                out.alpha.resize(size_t(out.width) * size_t(out.height));
            for (int y = 0; y < out.height; ++y) {
                std::copy_n(image.pixel(l, t + y), size_t(out.width) * 3, out.pixel(0, y));
                if (hasAlpha)
                    std::copy_n(image.alpha.data() + size_t(t + y) * size_t(image.width) + size_t(l), out.width,
                                out.alpha.data() + size_t(y) * size_t(out.width));
            }
            image = std::move(out);
        }
    }
    return image;
}

// MARK: - The recipe

FloatImage EditRenderer::renderFloat(FloatImage image, const EditRecipe &recipe, const RenderOptions &options)
{
    if (image.isNull())
        return image;
    const PhotoEdits &edits = recipe.edits;
    const FloatImage source = edits.masks.empty() ? FloatImage() : image;
    if (recipe.raw && !recipe.raw->isIdentity() && !options.developed)
        applyRawApproximation(image, *recipe.raw);
    if (!options.skipRetouch && !recipe.retouch.empty())
        applyRetouch(image, recipe.retouch);
    applyNoiseReduction(image, edits.adjustments.noiseReduction, edits.adjustments.colorNoiseReduction);
    if (edits.autoEnhance)
        applyAutoEnhance(image);
    applyAdjustments(image, edits.adjustments, false);
    applyCurves(image, edits.curves);
    applyColorMixer(image, edits.colorMixer);
    if (!edits.masks.empty()) {
        auto provider = options.masks ? options.masks : DefaultMaskProvider::shared();
        applyMasks(image, edits.masks, source, provider.get());
    }
    applyFilter(image, edits.filter);
    applySharpness(image, edits.adjustments.sharpness);
    applyVignette(image, edits.adjustments.vignette);
    return applyGeometry(image, edits, options.crops);
}

QImage EditRenderer::render(const QImage &input, const EditRecipe &recipe, const RenderOptions &options)
{
    QImage output = renderFloat(FloatImage::fromImage(input), recipe, options).toImage();
    // The edit works on the picture's own values (Display P3 and sRGB share the transfer curve); its colour profile
    // stays with them, so a file written from the result embeds it ("Apply edits to the file", EDIT-FORMAT §6) and
    // wide-gamut colours are neither clipped nor shown as sRGB.
    if (const QColorSpace space = input.colorSpace();
        space.isValid() && space.colorModel() == QColorSpace::ColorModel::Rgb)
        output.setColorSpace(space);
    return output;
}

} // namespace ncp::edit
