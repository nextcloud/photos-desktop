// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditRenderer.h"

#include <QPainter>
#include <QPainterPath>
#include <QThread>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ncp::edit {

namespace {

constexpr double pi = 3.14159265358979323846;

inline float clamp01(float v)
{
    return v < 0 ? 0 : (v > 1 ? 1 : v);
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
std::vector<float> gaussianKernel(double sigma)
{
    const int radius = std::max(1, int(std::ceil(sigma * 3)));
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
void blurChannels(std::vector<float> &data, int w, int h, int channels, double sigma)
{
    if (sigma < 0.3 || w <= 0 || h <= 0)
        return;
    const auto kernel = gaussianKernel(sigma);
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

EditRenderer::Pixel EditRenderer::colorControls(Pixel p, double contrast, double brightness, double saturation)
{
    const float luma = luma709(p.r, p.g, p.b);
    const float s = float(saturation);
    const float c = float(contrast);
    const float b = float(brightness);
    const auto apply = [&](float v) { return ((luma + (v - luma) * s) - 0.5f) * c + 0.5f + b; };
    return {apply(p.r), apply(p.g), apply(p.b)};
}

EditRenderer::Pixel EditRenderer::highlightShadow(Pixel p, double highlights, double shadows)
{
    const double y = std::clamp(double(luma709(p.r, p.g, p.b)), 0.0, 1.0);
    double y1 = y;
    if (shadows != 0) {
        const double gamma = shadows > 0 ? 1 / (1 + 0.8 * shadows) : 1 + 0.8 * -shadows;
        const double w = (1 - y) * (1 - y);
        y1 = (1 - w) * y + w * std::pow(y, gamma);
    }
    if (highlights != 1) {
        const double amount = std::clamp(1 - highlights, 0.0, 1.0);
        const double gamma = 1 / (1 + amount);
        const double w = y * y;
        y1 = (1 - w) * y1 + w * (1 - std::pow(std::max(0.0, 1 - y1), gamma));
    }
    if (y > 1e-4) {
        const float k = float(y1 / y);
        return {p.r * k, p.g * k, p.b * k};
    }
    const float d = float(y1 - y);
    return {p.r + d, p.g + d, p.b + d};
}

EditRenderer::Pixel EditRenderer::vibrance(Pixel p, double amount)
{
    const float mx = std::max({p.r, p.g, p.b});
    const float mn = std::min({p.r, p.g, p.b});
    const double saturation = mx > 1e-5f ? std::clamp(double(mx - mn) / mx, 0.0, 1.0) : 0;
    double protect = 1;
    if (amount > 0 && mx - mn > 1e-5f) {
        const auto hsl = ColorMixer::hsl(clamp01(p.r), clamp01(p.g), clamp01(p.b));
        const double hue = hsl[0];
        const double skin = hue <= 50 ? std::max(0.0, 1 - std::abs(hue - 25) / 25) : 0;
        protect = 1 - 0.5 * skin;
    }
    const float factor = float(1 + amount * (1 - saturation) * protect);
    const float luma = luma709(p.r, p.g, p.b);
    return {luma + (p.r - luma) * factor, luma + (p.g - luma) * factor, luma + (p.b - luma) * factor};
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
            // +v is green; a positive tint moves the white towards magenta.
            const double offset = -tint / 3000.0;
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
    if (filter == Filter::None)
        return p;
    const float r = clamp01(p.r), g = clamp01(p.g), b = clamp01(p.b);
    const float luma = luma709(r, g, b);
    const auto saturate = [&](float v, float s) { return luma + (v - luma) * s; };
    const auto contrast = [](float v, float c) { return (v - 0.5f) * c + 0.5f; };
    switch (filter) {
    case Filter::None:
        break;
    case Filter::Vivid: // CIPhotoEffectChrome: exaggerated colour
        return {contrast(saturate(r, 1.3f), 1.08f), contrast(saturate(g, 1.3f), 1.08f), contrast(saturate(b, 1.3f), 1.08f)};
    case Filter::VividWarm: // CIPhotoEffectTransfer: warm colours emphasised
        return {contrast(saturate(r, 1.2f) * 1.06f + 0.01f, 1.05f), contrast(saturate(g, 1.2f), 1.05f),
                contrast(saturate(b, 1.2f) * 0.9f, 1.05f)};
    case Filter::VividCool: // CIPhotoEffectProcess: cool colours emphasised
        return {contrast(saturate(r, 1.15f) * 0.92f, 1.03f), contrast(saturate(g, 1.15f), 1.03f),
                contrast(saturate(b, 1.15f) * 1.08f + 0.01f, 1.03f)};
    case Filter::Dramatic: // CIPhotoEffectFade: diminished colour, faded blacks and whites
        return {0.06f + 0.88f * saturate(r, 0.55f), 0.06f + 0.88f * saturate(g, 0.55f), 0.06f + 0.88f * saturate(b, 0.55f)};
    case Filter::Mono: { // CIPhotoEffectMono: black and white, low contrast
        const float v = 0.03f + 0.94f * contrast(luma, 0.92f);
        return {v, v, v};
    }
    case Filter::Silvertone: { // CIPhotoEffectTonal: black and white, contrast kept
        const float v = contrast(luma, 1.05f);
        return {v, v, v};
    }
    case Filter::Noir: { // CIPhotoEffectNoir: black and white, exaggerated contrast
        const float v = std::pow(clamp01(contrast(luma, 1.5f)), 1.1f);
        return {v, v, v};
    }
    }
    return p;
}

double EditRenderer::vignetteFactor(double d, double intensity)
{
    return std::max(0.0, 1 - intensity * 0.5 * std::pow(std::clamp(d, 0.0, 1.0), 2.2));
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
    // CISharpenLuminance (radius 1.69 px): the luma's detail above a small blur, added back × sharpness.
    GrayImage luma{image.width, image.height, std::vector<float>(size_t(image.width) * size_t(image.height))};
    for (size_t i = 0; i < luma.values.size(); ++i)
        luma.values[i] = luma709(image.rgb[i * 3], image.rgb[i * 3 + 1], image.rgb[i * 3 + 2]);
    GrayImage blurred = luma;
    gaussianBlur(blurred, 1.0);
    const float amount = float(sharpness);
    for (size_t i = 0; i < luma.values.size(); ++i) {
        const float detail = (luma.values[i] - blurred.values[i]) * amount;
        image.rgb[i * 3] += detail;
        image.rgb[i * 3 + 1] += detail;
        image.rgb[i * 3 + 2] += detail;
    }
}

void EditRenderer::applyVignette(FloatImage &image, double intensity)
{
    if (intensity <= 0)
        return;
    const double cx = image.width / 2.0, cy = image.height / 2.0;
    const double half = std::hypot(cx, cy);
    parallelRows(image.height, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            float *px = image.pixel(0, y);
            for (int x = 0; x < image.width; ++x, px += 3) {
                const double d = std::hypot(x + 0.5 - cx, y + 0.5 - cy) / half;
                const float f = float(vignetteFactor(d, intensity));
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
            FloatImage blurred = image;
            gaussianBlur(blurred, radius);
            // CIColorBlendMode (W3C "color"): hue and saturation of the blurred picture, luminosity of the original.
            parallelRows(image.height, [&](int y0, int y1) {
                for (int y = y0; y < y1; ++y) {
                    float *px = image.pixel(0, y);
                    const float *bl = blurred.pixel(0, y);
                    for (int x = 0; x < image.width; ++x, px += 3, bl += 3) {
                        const auto lum = [](float r, float g, float b) { return 0.3f * r + 0.59f * g + 0.11f * b; };
                        const float l = lum(px[0], px[1], px[2]);
                        const float d = l - lum(bl[0], bl[1], bl[2]);
                        float c[3] = {bl[0] + d, bl[1] + d, bl[2] + d};
                        const float cl = lum(c[0], c[1], c[2]);
                        const float n = std::min({c[0], c[1], c[2]});
                        const float m = std::max({c[0], c[1], c[2]});
                        for (float &v : c) {
                            if (n < 0 && cl - n > 1e-6f)
                                v = cl + (v - cl) * cl / (cl - n);
                            if (m > 1 && m - cl > 1e-6f)
                                v = cl + (v - cl) * (1 - cl) / (m - cl);
                        }
                        px[0] = c[0];
                        px[1] = c[1];
                        px[2] = c[2];
                    }
                }
            });
        }
    }
    if (luminance > 0) {
        // CINoiseReduction (noiseLevel n × 0.06, sharpness 0.6 − n × 0.3): changes of luma below the noise level are
        // smoothed (5 × 5, weighted by how far below), then edges above it sharpened a little.
        const float level = float(std::min(1.0, luminance) * 0.06);
        const float sharp = float(0.6 - std::min(1.0, luminance) * 0.3);
        const int w = image.width, h = image.height;
        std::vector<float> luma(size_t(w) * size_t(h));
        for (size_t i = 0; i < luma.size(); ++i)
            luma[i] = luma709(image.rgb[i * 3], image.rgb[i * 3 + 1], image.rgb[i * 3 + 2]);
        std::vector<float> smooth(luma.size());
        parallelRows(h, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < w; ++x) {
                    const float center = luma[size_t(y) * size_t(w) + size_t(x)];
                    float sum = 0, weights = 0;
                    for (int dy = -2; dy <= 2; ++dy) {
                        const int yy = std::clamp(y + dy, 0, h - 1);
                        for (int dx = -2; dx <= 2; ++dx) {
                            const int xx = std::clamp(x + dx, 0, w - 1);
                            const float v = luma[size_t(yy) * size_t(w) + size_t(xx)];
                            const float closeness = std::max(0.0f, 1 - std::abs(v - center) / level);
                            const float wgt = closeness * closeness * std::exp(-float(dx * dx + dy * dy) / 4.5f);
                            sum += v * wgt;
                            weights += wgt;
                        }
                    }
                    smooth[size_t(y) * size_t(w) + size_t(x)] = weights > 0 ? sum / weights : center;
                }
            }
        });
        GrayImage blurred{w, h, smooth};
        gaussianBlur(blurred, 1.0);
        for (size_t i = 0; i < luma.size(); ++i) {
            const float edge = smooth[i] - blurred.values[i];
            const float target = smooth[i] + (std::abs(edge) > level ? sharp * 0.5f * edge : 0.0f);
            const float d = target - luma[i];
            image.rgb[i * 3] += d;
            image.rgb[i * 3 + 1] += d;
            image.rgb[i * 3 + 2] += d;
        }
    }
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
        applyNoiseReduction(image, *raw.noiseReduction * 0.04 / 0.06, 0);
    if (raw.colorNoiseReduction && *raw.colorNoiseReduction > 0)
        applyNoiseReduction(image, 0, *raw.colorNoiseReduction);
}

// MARK: - Masks

std::optional<GrayImage> EditRenderer::skyMask(const FloatImage &source)
{
    if (source.isNull())
        return std::nullopt;
    const double scale = std::min(1.0, 192.0 / std::max(source.width, source.height));
    const FloatImage small = source.scaled(int(std::round(source.width * scale)), int(std::round(source.height * scale)));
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
    GrayImage mask{w, h, std::vector<float>(luma.size())};
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float sum = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    sum += sky[size_t(std::clamp(y + dy, 0, h - 1)) * size_t(w) + size_t(std::clamp(x + dx, 0, w - 1))];
            mask.values[size_t(y) * size_t(w) + size_t(x)] = sum / 9;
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
    // Scaled up smoothly (the Apple app follows the picture's edges; a plain smooth scale here).
    return small->scaled(source.width, source.height);
}

std::shared_ptr<MaskProvider> DefaultMaskProvider::shared()
{
    static const auto provider = std::make_shared<DefaultMaskProvider>();
    return provider;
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
            for (int c = 0; c < 3; ++c)
                image.rgb[i * 3 + size_t(c)] = a * adjusted.rgb[i * 3 + size_t(c)] + (1 - a) * image.rgb[i * 3 + size_t(c)];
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

/// One stroke as a side × side mask of the window (`toSquare` maps picture pixels into it), cut at half and grown.
std::vector<uint8_t> strokeMask(const RetouchStroke &stroke, int width, int height, const QTransform &toSquare, int side,
                                double scale)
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
    double growth = 4;
    if (stroke.kind == RetouchStroke::Kind::Area)
        growth = std::max(growth, stroke.grow * std::min(width, height) * scale);
    return dilate(mask, side, side, growth);
}
} // namespace

void EditRenderer::applyRetouch(FloatImage &image, const std::vector<RetouchStroke> &strokes)
{
    constexpr int side = 512;
    const int width = image.width, height = image.height;
    if (strokes.empty() || width < 2 || height < 2)
        return;
    for (size_t index = 0; index < strokes.size(); ++index) {
        const auto own = pixelBounds(strokes[index], width, height);
        if (!own)
            continue;
        const PixelRect near{own->x - own->w / 4 - 2, own->y - own->h / 4 - 2, own->w * 1.5 + 4, own->h * 1.5 + 4};
        std::vector<const RetouchStroke *> together;
        PixelRect bounds = *own;
        for (size_t e = 0; e < index; ++e) {
            if (const auto b = pixelBounds(strokes[e], width, height); b && b->intersects(near)) {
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

        std::vector<uint8_t> holes(size_t(side) * size_t(side), 0);
        for (const auto *stroke : together) {
            const auto mask = strokeMask(*stroke, width, height, toSquare, side, (sx + sy) / 2);
            for (size_t i = 0; i < holes.size(); ++i)
                holes[i] = std::max(holes[i], mask[i]);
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
        // Turned counterclockwise (as seen) around the centre, then the largest centred rectangle of the picture's
        // aspect: s = 1 / (|cos a| + |sin a| × long / short).
        const double angle = edits.straighten * pi / 180;
        const double w = image.width, h = image.height;
        const double s = 1 / (std::abs(std::cos(angle)) + std::abs(std::sin(angle)) * std::max(w, h) / std::min(w, h));
        const int ow = std::max(1, int(std::round(w * s))), oh = std::max(1, int(std::round(h * s)));
        FloatImage out(ow, oh);
        const bool hasAlpha = !image.alpha.empty();
        if (hasAlpha)
            out.alpha.resize(size_t(ow) * size_t(oh));
        const double c = std::cos(angle), sn = std::sin(angle);
        parallelRows(oh, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                for (int x = 0; x < ow; ++x) {
                    const double dx = x + 0.5 - ow / 2.0, dy = y + 0.5 - oh / 2.0;
                    const double fx = std::clamp(w / 2 + dx * c - dy * sn - 0.5, 0.0, w - 1);
                    const double fy = std::clamp(h / 2 + dx * sn + dy * c - 0.5, 0.0, h - 1);
                    const int x0 = int(fx), y0i = int(fy);
                    const int x1 = std::min(image.width - 1, x0 + 1), y1i = std::min(image.height - 1, y0i + 1);
                    const float tx = float(fx - x0), ty = float(fy - y0i);
                    float *o = out.pixel(x, y);
                    for (int ch = 0; ch < 3; ++ch) {
                        const float a = image.pixel(x0, y0i)[ch] * (1 - tx) + image.pixel(x1, y0i)[ch] * tx;
                        const float b = image.pixel(x0, y1i)[ch] * (1 - tx) + image.pixel(x1, y1i)[ch] * tx;
                        o[ch] = a * (1 - ty) + b * ty;
                    }
                    if (hasAlpha) {
                        const auto al = [&](int xx, int yy) { return image.alpha[size_t(yy) * size_t(image.width) + size_t(xx)]; };
                        out.alpha[size_t(y) * size_t(ow) + size_t(x)] =
                            (al(x0, y0i) * (1 - tx) + al(x1, y0i) * tx) * (1 - ty) + (al(x0, y1i) * (1 - tx) + al(x1, y1i) * tx) * ty;
                    }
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
    return renderFloat(FloatImage::fromImage(input), recipe, options).toImage();
}

} // namespace ncp::edit
