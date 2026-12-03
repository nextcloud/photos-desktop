// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditRecipe.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QTimeZone>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

Q_LOGGING_CATEGORY(lcEditRecipe, "ncp.edit.recipe")

namespace ncp::edit {

namespace {
double clamp(double value, double low, double high)
{
    return std::min(high, std::max(low, value));
}

/// A finite number, or nothing (wrong type, not a number: "unchanged", EDIT-FORMAT §3.1).
std::optional<double> number(const QJsonValue &value)
{
    if (!value.isDouble())
        return std::nullopt;
    const double d = value.toDouble();
    return std::isfinite(d) ? std::optional<double>(d) : std::nullopt;
}

std::optional<bool> boolean(const QJsonValue &value)
{
    return value.isBool() ? std::optional<bool>(value.toBool()) : std::nullopt;
}

std::optional<int> integer(const QJsonValue &value)
{
    const auto d = number(value);
    if (!d || std::floor(*d) != *d || std::abs(*d) > 1e9)
        return std::nullopt;
    return int(*d);
}
} // namespace

// MARK: - CropRect

bool CropRect::isFull() const
{
    return std::abs(x) < 1e-6 && std::abs(y) < 1e-6 && std::abs(width - 1) < 1e-6 && std::abs(height - 1) < 1e-6;
}

double CropRect::pixelAspect(QSizeF size) const
{
    if (height <= 0 || size.height() <= 0)
        return 1;
    return (width * size.width()) / (height * size.height());
}

void CropRect::pixelRect(int w, int h, int *left, int *top, int *right, int *bottom) const
{
    int l = int(std::round(x * w));
    int r = int(std::round(maxX() * w));
    int t = int(std::round(y * h));
    int b = int(std::round(maxY() * h));
    l = std::clamp(l, 0, std::max(0, w - 1));
    t = std::clamp(t, 0, std::max(0, h - 1));
    r = std::clamp(std::max(r, l + 1), 1, w);
    b = std::clamp(std::max(b, t + 1), 1, h);
    *left = l;
    *top = t;
    *right = r;
    *bottom = b;
}

CropRect CropRect::centered(double aspect, QSizeF size)
{
    if (aspect <= 0 || size.width() <= 0 || size.height() <= 0)
        return {};
    const double pictureAspect = size.width() / size.height();
    if (pictureAspect > aspect) {
        const double w = aspect / pictureAspect;
        return {(1 - w) / 2, 0, w, 1};
    }
    const double h = pictureAspect / aspect;
    return {0, (1 - h) / 2, 1, h};
}

std::optional<CropRect> CropRect::sanitized(CropRect crop)
{
    for (const double v : {crop.x, crop.y, crop.width, crop.height}) {
        if (!std::isfinite(v))
            return std::nullopt;
    }
    const double w = std::min(1.0, std::max(minimumSide, crop.width));
    const double h = std::min(1.0, std::max(minimumSide, crop.height));
    const CropRect result{std::min(1 - w, std::max(0.0, crop.x)), std::min(1 - h, std::max(0.0, crop.y)), w, h};
    if (result.isFull())
        return std::nullopt;
    return result;
}

CropRect CropRect::dragged(Handle handle, double dx, double dy, std::optional<double> lockedAspect, QSizeF size) const
{
    if (handle == Handle::Move)
        return {std::min(std::max(0.0, x + dx), 1 - width), std::min(std::max(0.0, y + dy), 1 - height), width, height};
    if (lockedAspect && *lockedAspect > 0 && size.width() > 0 && size.height() > 0)
        return resized(handle, dx, dy, (size.width() / size.height()) / *lockedAspect);
    const bool movesLeft = handle == Handle::TopLeft || handle == Handle::Left || handle == Handle::BottomLeft;
    const bool movesRight = handle == Handle::TopRight || handle == Handle::Right || handle == Handle::BottomRight;
    const bool movesTop = handle == Handle::TopLeft || handle == Handle::Top || handle == Handle::TopRight;
    const bool movesBottom = handle == Handle::BottomLeft || handle == Handle::Bottom || handle == Handle::BottomRight;
    double left = x, right = maxX(), top = y, bottom = maxY();
    if (movesLeft)
        left = std::min(std::max(0.0, left + dx), right - minimumSide);
    if (movesRight)
        right = std::max(std::min(1.0, right + dx), left + minimumSide);
    if (movesTop)
        top = std::min(std::max(0.0, top + dy), bottom - minimumSide);
    if (movesBottom)
        bottom = std::max(std::min(1.0, bottom + dy), top + minimumSide);
    return {left, top, right - left, bottom - top};
}

CropRect CropRect::resized(Handle handle, double dx, double dy, double ratio) const
{
    const bool movesLeft = handle == Handle::TopLeft || handle == Handle::Left || handle == Handle::BottomLeft;
    const bool movesRight = handle == Handle::TopRight || handle == Handle::Right || handle == Handle::BottomRight;
    const bool movesTop = handle == Handle::TopLeft || handle == Handle::Top || handle == Handle::TopRight;
    const bool movesBottom = handle == Handle::BottomLeft || handle == Handle::Bottom || handle == Handle::BottomRight;
    const double minimum = std::max(minimumSide, minimumSide / ratio);
    const bool horizontal = movesLeft || movesRight;
    const bool vertical = movesTop || movesBottom;
    const double fromX = movesLeft ? width - dx : width + dx;
    const double fromY = (movesTop ? height - dy : height + dy) / ratio;
    double newWidth;
    if (horizontal && vertical)
        newWidth = std::abs(fromX - width) >= std::abs(fromY - width) ? fromX : fromY;
    else
        newWidth = horizontal ? fromX : fromY;
    const double centerX = x + width / 2;
    const double centerY = y + height / 2;
    const double maxWidth = movesLeft ? maxX() : movesRight ? 1 - x : 2 * std::min(centerX, 1 - centerX);
    const double maxHeight = movesTop ? maxY() : movesBottom ? 1 - y : 2 * std::min(centerY, 1 - centerY);
    newWidth = std::min({newWidth, maxWidth, maxHeight / ratio});
    newWidth = std::max(newWidth, std::min({minimum, maxWidth, maxHeight / ratio}));
    const double newHeight = newWidth * ratio;
    const double newX = movesLeft ? maxX() - newWidth : movesRight ? x : centerX - newWidth / 2;
    const double newY = movesTop ? maxY() - newHeight : movesBottom ? y : centerY - newHeight / 2;
    return {newX, newY, newWidth, newHeight};
}

// MARK: - Names

QString aspectName(Aspect aspect)
{
    switch (aspect) {
    case Aspect::Free: return u"free"_s;
    case Aspect::Original: return u"original"_s;
    case Aspect::Square: return u"square"_s;
    case Aspect::FourThree: return u"4:3"_s;
    case Aspect::SixteenNine: return u"16:9"_s;
    case Aspect::ThreeTwo: return u"3:2"_s;
    }
    return u"original"_s;
}

std::optional<Aspect> aspectFromName(const QString &name)
{
    for (const auto a : {Aspect::Free, Aspect::Original, Aspect::Square, Aspect::FourThree, Aspect::SixteenNine, Aspect::ThreeTwo}) {
        if (aspectName(a) == name)
            return a;
    }
    return std::nullopt;
}

std::optional<double> aspectRatio(Aspect aspect, QSizeF size)
{
    if (size.width() <= 0 || size.height() <= 0)
        return std::nullopt;
    double ratio = 0;
    switch (aspect) {
    case Aspect::Free: return std::nullopt;
    case Aspect::Original: return size.width() / size.height();
    case Aspect::Square: ratio = 1; break;
    case Aspect::FourThree: ratio = 4.0 / 3.0; break;
    case Aspect::SixteenNine: ratio = 16.0 / 9.0; break;
    case Aspect::ThreeTwo: ratio = 3.0 / 2.0; break;
    }
    return size.width() >= size.height() ? ratio : 1 / ratio;
}

QString filterName(Filter filter)
{
    switch (filter) {
    case Filter::None: return u"none"_s;
    case Filter::Vivid: return u"vivid"_s;
    case Filter::VividWarm: return u"vividWarm"_s;
    case Filter::VividCool: return u"vividCool"_s;
    case Filter::Dramatic: return u"dramatic"_s;
    case Filter::Mono: return u"mono"_s;
    case Filter::Silvertone: return u"silvertone"_s;
    case Filter::Noir: return u"noir"_s;
    }
    return u"none"_s;
}

std::optional<Filter> filterFromName(const QString &name)
{
    for (const auto f : allFilters) {
        if (filterName(f) == name)
            return f;
    }
    return std::nullopt;
}

QString maskTargetName(MaskTarget target)
{
    switch (target) {
    case MaskTarget::Subject: return u"subject"_s;
    case MaskTarget::Background: return u"background"_s;
    case MaskTarget::Sky: return u"sky"_s;
    case MaskTarget::People: return u"people"_s;
    }
    return {};
}

std::optional<MaskTarget> maskTargetFromName(const QString &name)
{
    for (const auto t : {MaskTarget::Subject, MaskTarget::Background, MaskTarget::Sky, MaskTarget::People}) {
        if (maskTargetName(t) == name)
            return t;
    }
    return std::nullopt;
}

// MARK: - ToneCurve

ToneCurve::ToneCurve()
    : m_points{{0, 0}, {1, 1}}
{
}

ToneCurve::ToneCurve(std::vector<CurvePoint> points)
{
    std::vector<CurvePoint> clean;
    for (const auto &p : points) {
        if (std::isfinite(p.x) && std::isfinite(p.y))
            clean.push_back({clamp(p.x, 0, 1), clamp(p.y, 0, 1)});
    }
    std::stable_sort(clean.begin(), clean.end(), [](const CurvePoint &a, const CurvePoint &b) { return a.x < b.x; });
    std::vector<CurvePoint> merged;
    for (const auto &p : clean) {
        if (!merged.empty() && p.x - merged.back().x < minimumGap)
            merged.back() = p;
        else
            merged.push_back(p);
    }
    if (merged.size() > size_t(maximumPoints)) {
        const auto last = merged.back();
        merged.resize(maximumPoints - 1);
        merged.push_back(last);
    }
    m_points = merged.size() >= 2 ? merged : std::vector<CurvePoint>{{0, 0}, {1, 1}};
}

bool ToneCurve::isIdentity() const
{
    if (m_points.front().x != 0 || m_points.back().x != 1)
        return false;
    return std::all_of(m_points.begin(), m_points.end(), [](const CurvePoint &p) { return std::abs(p.x - p.y) < 0.0005; });
}

ToneCurve ToneCurve::adding(CurvePoint point) const
{
    auto next = m_points;
    next.push_back(point);
    return ToneCurve(next);
}

ToneCurve ToneCurve::removing(int index) const
{
    if (index <= 0 || index >= int(m_points.size()) - 1)
        return *this;
    auto next = m_points;
    next.erase(next.begin() + index);
    return ToneCurve(next);
}

ToneCurve ToneCurve::moving(int index, CurvePoint point) const
{
    if (index < 0 || index >= int(m_points.size()))
        return *this;
    auto next = m_points;
    const int count = int(m_points.size());
    const double lower = index > 0 ? m_points[size_t(index - 1)].x + minimumGap : 0;
    const double upper = index < count - 1 ? m_points[size_t(index + 1)].x - minimumGap : 1;
    const double x = index == 0 && count > 1 ? std::min(point.x, upper) : std::min(upper, std::max(lower, point.x));
    next[size_t(index)] = {clamp(x, 0, 1), clamp(point.y, 0, 1)};
    return ToneCurve(next);
}

std::vector<double> ToneCurve::tangents() const
{
    const size_t count = m_points.size();
    std::vector<double> slopes(count - 1, 0.0);
    for (size_t k = 0; k + 1 < count; ++k) {
        const double dx = m_points[k + 1].x - m_points[k].x;
        slopes[k] = dx > 0 ? (m_points[k + 1].y - m_points[k].y) / dx : 0;
    }
    std::vector<double> m(count, 0.0);
    m[0] = slopes[0];
    m[count - 1] = slopes[count - 2];
    for (size_t k = 1; k + 1 < count; ++k)
        m[k] = slopes[k - 1] * slopes[k] <= 0 ? 0 : (slopes[k - 1] + slopes[k]) / 2;
    for (size_t k = 0; k + 1 < count; ++k) {
        if (slopes[k] == 0) {
            m[k] = 0;
            m[k + 1] = 0;
            continue;
        }
        const double a = m[k] / slopes[k];
        const double b = m[k + 1] / slopes[k];
        const double length = a * a + b * b;
        if (length > 9) {
            const double t = 3 / std::sqrt(length);
            m[k] = t * a * slopes[k];
            m[k + 1] = t * b * slopes[k];
        }
    }
    return m;
}

double ToneCurve::value(double x) const
{
    const auto m = tangents();
    const auto &p = m_points;
    if (x <= p.front().x)
        return p.front().y;
    if (x >= p.back().x)
        return p.back().y;
    size_t k = 0;
    while (k + 2 < p.size() && x > p[k + 1].x)
        ++k;
    const double h = p[k + 1].x - p[k].x;
    const double t = h > 0 ? (x - p[k].x) / h : 0;
    const double t2 = t * t;
    const double t3 = t2 * t;
    const double y = (2 * t3 - 3 * t2 + 1) * p[k].y + (t3 - 2 * t2 + t) * h * m[k] + (-2 * t3 + 3 * t2) * p[k + 1].y +
                     (t3 - t2) * h * m[k + 1];
    return clamp(y, 0, 1);
}

std::vector<double> ToneCurve::table(int count) const
{
    std::vector<double> result(size_t(std::max(0, count)));
    const auto m = tangents();
    const auto &p = m_points;
    size_t k = 0;
    for (int i = 0; i < count; ++i) {
        const double x = count > 1 ? double(i) / double(count - 1) : 0;
        double y;
        if (x <= p.front().x) {
            y = p.front().y;
        } else if (x >= p.back().x) {
            y = p.back().y;
        } else {
            while (k + 2 < p.size() && x > p[k + 1].x)
                ++k;
            const double h = p[k + 1].x - p[k].x;
            const double t = h > 0 ? (x - p[k].x) / h : 0;
            const double t2 = t * t;
            const double t3 = t2 * t;
            y = (2 * t3 - 3 * t2 + 1) * p[k].y + (t3 - 2 * t2 + t) * h * m[k] + (-2 * t3 + 3 * t2) * p[k + 1].y +
                (t3 - t2) * h * m[k + 1];
        }
        result[size_t(i)] = clamp(y, 0, 1);
    }
    return result;
}

bool ToneCurves::isIdentity() const
{
    return std::all_of(channels.begin(), channels.end(), [](const ToneCurve &c) { return c.isIdentity(); });
}

QString ToneCurves::channelName(int channel)
{
    static const char16_t *names[] = {u"rgb", u"red", u"green", u"blue"};
    return channel >= 0 && channel < 4 ? QString::fromUtf16(names[channel]) : QString();
}

std::vector<float> ToneCurves::table() const
{
    const int size = tableSize;
    const auto master = channels[Rgb].table(size);
    std::array<std::vector<double>, 3> perChannel;
    for (int c = 0; c < 3; ++c) {
        if (!channels[size_t(c + 1)].isIdentity())
            perChannel[size_t(c)] = channels[size_t(c + 1)].table(size);
    }
    std::vector<float> data(size_t(size) * 3);
    for (int i = 0; i < size; ++i) {
        const double level = master[size_t(i)];
        for (int c = 0; c < 3; ++c) {
            const auto &t = perChannel[size_t(c)];
            if (t.empty()) {
                data[size_t(i) * 3 + size_t(c)] = float(level);
                continue;
            }
            const double position = level * (size - 1);
            const int lower = std::clamp(int(std::floor(position)), 0, size - 1);
            const int upper = std::min(size - 1, lower + 1);
            const double fraction = position - lower;
            data[size_t(i) * 3 + size_t(c)] = float(t[size_t(lower)] + (t[size_t(upper)] - t[size_t(lower)]) * fraction);
        }
    }
    return data;
}

// MARK: - ColorMixer

double ColorMixer::bandHue(int band)
{
    static constexpr double hues[] = {0, 30, 60, 120, 180, 225, 270, 315};
    return band >= 0 && band < BandCount ? hues[band] : 0;
}

QString ColorMixer::bandName(int band)
{
    static const char16_t *names[] = {u"red", u"orange", u"yellow", u"green", u"aqua", u"blue", u"purple", u"magenta"};
    return band >= 0 && band < BandCount ? QString::fromUtf16(names[band]) : QString();
}

bool ColorMixer::isIdentity() const
{
    return std::all_of(bands.begin(), bands.end(), [](const MixerAdjustment &a) { return a.isIdentity(); });
}

std::array<std::pair<int, double>, 2> ColorMixer::weights(double hue)
{
    const double h = std::fmod(std::fmod(hue, 360) + 360, 360);
    for (int band = 0; band < BandCount; ++band) {
        const int next = (band + 1) % BandCount;
        const double start = bandHue(band);
        double end = bandHue(next);
        if (end <= start)
            end += 360;
        double x = h;
        if (x < start)
            x += 360;
        if (x >= start && x < end) {
            const double t = (x - start) / (end - start);
            return {{{band, 1 - t}, {next, t}}};
        }
    }
    return {{{Red, 1}, {Orange, 0}}};
}

std::array<double, 3> ColorMixer::hsl(double r, double g, double b)
{
    const double maximum = std::max({r, g, b});
    const double minimum = std::min({r, g, b});
    const double lightness = (maximum + minimum) / 2;
    const double delta = maximum - minimum;
    if (delta <= 0)
        return {0, 0, lightness};
    const double saturation = delta / (1 - std::abs(2 * lightness - 1));
    double hue;
    if (maximum == r)
        hue = std::fmod((g - b) / delta, 6);
    else if (maximum == g)
        hue = (b - r) / delta + 2;
    else
        hue = (r - g) / delta + 4;
    hue *= 60;
    if (hue < 0)
        hue += 360;
    return {hue, std::min(1.0, saturation), lightness};
}

std::array<double, 3> ColorMixer::rgb(double hue, double saturation, double lightness)
{
    const double h = std::fmod(std::fmod(hue, 360) + 360, 360) / 60;
    const double chroma = (1 - std::abs(2 * lightness - 1)) * saturation;
    const double x = chroma * (1 - std::abs(std::fmod(h, 2) - 1));
    const double m = lightness - chroma / 2;
    double r, g, b;
    if (h < 1) {
        r = chroma; g = x; b = 0;
    } else if (h < 2) {
        r = x; g = chroma; b = 0;
    } else if (h < 3) {
        r = 0; g = chroma; b = x;
    } else if (h < 4) {
        r = 0; g = x; b = chroma;
    } else if (h < 5) {
        r = x; g = 0; b = chroma;
    } else {
        r = chroma; g = 0; b = x;
    }
    return {clamp(r + m, 0, 1), clamp(g + m, 0, 1), clamp(b + m, 0, 1)};
}

std::array<double, 3> ColorMixer::map(double red, double green, double blue) const
{
    const auto [hue, saturation, lightness] = hsl(red, green, blue);
    if (saturation <= 0.0001)
        return {red, green, blue};
    double hueShift = 0, saturationChange = 0, luminanceChange = 0;
    for (const auto &[band, weight] : weights(hue)) {
        if (weight <= 0)
            continue;
        const auto &a = bands[size_t(band)];
        hueShift += weight * a.hue;
        saturationChange += weight * a.saturation;
        luminanceChange += weight * a.luminance;
    }
    const double newHue = hue + hueShift * maximumHueShift;
    const double newSaturation = clamp(saturation * (1 + saturationChange), 0, 1);
    const double room = luminanceChange > 0 ? 1 - lightness : lightness;
    const double newLightness = clamp(lightness + luminanceChange * 0.5 * saturation * room, 0, 1);
    return rgb(newHue, newSaturation, newLightness);
}

std::vector<float> ColorMixer::cube() const
{
    const int n = cubeSize;
    std::vector<float> values(size_t(n) * n * n * 3);
    const double step = 1.0 / (n - 1);
    for (int b = 0; b < n; ++b) {
        for (int g = 0; g < n; ++g) {
            for (int r = 0; r < n; ++r) {
                const auto mapped = map(r * step, g * step, b * step);
                const size_t offset = ((size_t(b) * n + size_t(g)) * n + size_t(r)) * 3;
                values[offset] = float(mapped[0]);
                values[offset + 1] = float(mapped[1]);
                values[offset + 2] = float(mapped[2]);
            }
        }
    }
    return values;
}

// MARK: - Adjustments

const std::vector<Adjustments::Spec> &Adjustments::specs()
{
    // The order the Apple app writes them in (and its editor shows them in).
    static const std::vector<Spec> list = {
        {u"exposure", &Adjustments::exposure, 0, -2, 2, true, false},
        {u"brightness", &Adjustments::brightness, 0, -0.5, 0.5, true, false},
        {u"contrast", &Adjustments::contrast, 1, 0.5, 1.5, true, false},
        {u"highlights", &Adjustments::highlights, 1, 0, 1, true, false},
        {u"shadows", &Adjustments::shadows, 0, -1, 1, true, false},
        {u"saturation", &Adjustments::saturation, 1, 0, 2, true, false},
        {u"vibrance", &Adjustments::vibrance, 0, -1, 1, true, false},
        {u"warmth", &Adjustments::warmth, 0, -1, 1, true, false},
        {u"tint", &Adjustments::tint, 0, -1, 1, true, false},
        {u"sharpness", &Adjustments::sharpness, 0, 0, 2, true, false},
        {u"vignette", &Adjustments::vignette, 0, 0, 2, false, false},
        {u"noiseReduction", &Adjustments::noiseReduction, 0, 0, 1, false, true},
        {u"colorNoiseReduction", &Adjustments::colorNoiseReduction, 0, 0, 1, false, true},
    };
    return list;
}

const Adjustments::Spec *Adjustments::spec(const QString &name)
{
    for (const auto &s : specs()) {
        if (name == QStringView(s.name))
            return &s;
    }
    return nullptr;
}

bool Adjustments::isIdentity(bool masksOnly) const
{
    for (const auto &s : specs()) {
        if (masksOnly && !s.inMasks)
            continue;
        if (this->*s.member != s.neutral)
            return false;
    }
    return true;
}

double Adjustments::value(const QString &name) const
{
    const auto *s = spec(name);
    return s ? this->*s->member : 0;
}

void Adjustments::setValue(const QString &name, double value)
{
    if (const auto *s = spec(name); s && std::isfinite(value))
        this->*s->member = clamp(value, s->minimum, s->maximum);
}

// MARK: - Retouch

std::vector<uint8_t> RetouchStroke::cells() const
{
    if (kind != Kind::Area || width <= 0 || height <= 0 || qint64(width) * height > 1'000'000)
        return {};
    std::vector<uint8_t> result;
    result.reserve(size_t(width) * size_t(height));
    bool on = false;
    for (const int run : runs) {
        if (run < 0 || result.size() + size_t(run) > size_t(width) * size_t(height))
            return {};
        result.insert(result.end(), size_t(run), on ? 255 : 0);
        on = !on;
    }
    if (result.size() != size_t(width) * size_t(height))
        return {};
    return result;
}

std::optional<std::array<double, 4>> RetouchStroke::bounds(QSizeF size) const
{
    if (size.width() <= 0 || size.height() <= 0)
        return std::nullopt;
    const double shortSide = std::min(size.width(), size.height());
    if (kind == Kind::Brush) {
        if (points.empty())
            return std::nullopt;
        double minX = points[0].x, maxX = points[0].x, minY = points[0].y, maxY = points[0].y;
        for (const auto &p : points) {
            minX = std::min(minX, p.x);
            maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y);
            maxY = std::max(maxY, p.y);
        }
        const double dx = radius * shortSide / size.width();
        const double dy = radius * shortSide / size.height();
        return std::array<double, 4>{minX - dx, minY - dy, maxX - minX + 2 * dx, maxY - minY + 2 * dy};
    }
    const auto c = cells();
    if (c.empty())
        return std::nullopt;
    int minX = width, minY = height, maxX = -1, maxY = -1;
    for (int yy = 0; yy < height; ++yy) {
        for (int xx = 0; xx < width; ++xx) {
            if (c[size_t(yy) * size_t(width) + size_t(xx)]) {
                minX = std::min(minX, xx);
                maxX = std::max(maxX, xx);
                minY = std::min(minY, yy);
                maxY = std::max(maxY, yy);
            }
        }
    }
    if (maxX < 0)
        return std::nullopt;
    const double dx = grow * shortSide / size.width() + 1.0 / width;
    const double dy = grow * shortSide / size.height() + 1.0 / height;
    return std::array<double, 4>{double(minX) / width - dx, double(minY) / height - dy,
                                 double(maxX - minX + 1) / width + 2 * dx, double(maxY - minY + 1) / height + 2 * dy};
}

double RetouchStroke::rounded(double value)
{
    return std::round(value * 100'000) / 100'000;
}

QJsonObject RetouchStroke::toJson() const
{
    QJsonObject nested;
    if (kind == Kind::Brush) {
        nested[u"radius"_s] = rounded(radius);
        QJsonArray list;
        for (const auto &p : points)
            list.append(QJsonArray{rounded(p.x), rounded(p.y)});
        nested[u"points"_s] = list;
        return {{u"brush"_s, nested}};
    }
    nested[u"width"_s] = width;
    nested[u"height"_s] = height;
    QJsonArray list;
    for (const int run : runs)
        list.append(run);
    nested[u"runs"_s] = list;
    if (grow != defaultGrow)
        nested[u"grow"_s] = rounded(grow);
    return {{u"area"_s, nested}};
}

std::optional<RetouchStroke> RetouchStroke::fromJson(const QJsonValue &value)
{
    const auto object = value.toObject();
    if (object.value(u"brush"_s).isObject()) {
        const auto brush = object.value(u"brush"_s).toObject();
        const auto radius = number(brush.value(u"radius"_s));
        RetouchStroke stroke;
        stroke.kind = Kind::Brush;
        if (brush.value(u"points"_s).toArray().size() > maximumBrushPoints)
            return std::nullopt;
        for (const auto &pair : brush.value(u"points"_s).toArray()) {
            const auto list = pair.toArray();
            if (list.size() != 2)
                continue;
            const auto px = number(list[0]);
            const auto py = number(list[1]);
            if (px && py)
                stroke.points.push_back({rounded(clamp(*px, 0, 1)), rounded(clamp(*py, 0, 1))});
        }
        if (!radius || *radius <= 0 || stroke.points.empty())
            return std::nullopt;
        stroke.radius = rounded(std::min(0.5, *radius));
        return stroke;
    }
    if (object.value(u"area"_s).isObject()) {
        const auto area = object.value(u"area"_s).toObject();
        const auto w = integer(area.value(u"width"_s));
        const auto h = integer(area.value(u"height"_s));
        // At most 192 cells on the long side (EDIT-FORMAT §4.9); a larger bitmap is not rendered, only kept.
        if (!w || !h || *w <= 0 || *h <= 0 || std::max(*w, *h) > maxAreaSide || !area.value(u"runs"_s).isArray() ||
            area.value(u"runs"_s).toArray().size() > 2 * qsizetype(*w) * *h + 2)
            return std::nullopt;
        RetouchStroke stroke;
        stroke.kind = Kind::Area;
        stroke.width = *w;
        stroke.height = *h;
        for (const auto &run : area.value(u"runs"_s).toArray()) {
            const auto r = integer(run);
            if (!r)
                return std::nullopt;
            stroke.runs.push_back(*r);
        }
        const auto grow = number(area.value(u"grow"_s));
        stroke.grow = grow ? rounded(clamp(*grow, 0, 0.1)) : defaultGrow;
        if (stroke.cells().empty())
            return std::nullopt;
        return stroke;
    }
    return std::nullopt;
}

// MARK: - PhotoEdits

PhotoEdits PhotoEdits::normalized() const
{
    PhotoEdits n = *this;
    n.rotation = ((n.rotation % 4) + 4) % 4;
    n.aspectLocked = false;
    if (n.crop && n.crop->isFull())
        n.crop.reset();
    if (n.aspect == Aspect::Free && !n.crop)
        n.aspect = Aspect::Original;
    if (n.curves.isIdentity())
        n.curves = ToneCurves();
    std::erase_if(n.masks, [](const MaskAdjustment &m) { return m.isIdentity(); });
    return n;
}

bool PhotoEdits::changesOnlyGeometry() const
{
    PhotoEdits look = normalized();
    look.rotation = 0;
    look.straighten = 0;
    look.flipped = false;
    look.aspect = Aspect::Original;
    look.crop.reset();
    return look == PhotoEdits();
}

bool PhotoEdits::hasGeometry() const
{
    const auto n = normalized();
    return n.rotation != 0 || n.straighten != 0 || n.flipped || n.aspect != Aspect::Original || n.crop.has_value();
}

void PhotoEdits::rotate(bool clockwise)
{
    const int step = clockwise != flipped ? 1 : 3;
    rotation = (((rotation + step) % 4) + 4) % 4;
    if (crop)
        crop = clockwise ? crop->rotatedClockwise() : crop->rotatedCounterclockwise();
}

void PhotoEdits::flip()
{
    flipped = !flipped;
    if (crop)
        crop = crop->flippedHorizontally();
}

std::optional<CropRect> cropArea(const PhotoEdits &edits, QSizeF size)
{
    if (edits.crop)
        return edits.crop->isFull() ? std::nullopt : edits.crop;
    if (edits.aspect == Aspect::Original)
        return std::nullopt;
    const auto ratio = aspectRatio(edits.aspect, size);
    if (!ratio)
        return std::nullopt;
    const auto area = CropRect::centered(*ratio, size);
    return area.isFull() ? std::nullopt : std::optional<CropRect>(area);
}

StraightenFrame straightenFrame(QSize size, double degrees)
{
    const double w = std::max(1, size.width()), h = std::max(1, size.height());
    const double angle = degrees * M_PI / 180;
    const double c = std::cos(angle), sn = std::sin(angle);
    const double s = 1 / (std::abs(c) + std::abs(sn) * std::max(w, h) / std::min(w, h));
    const std::array<std::array<double, 2>, 4> corners{{{0, 0}, {w * c, w * sn}, {-h * sn, h * c}, {w * c - h * sn, w * sn + h * c}}};
    double minX = 1e300, maxX = -1e300, minY = 1e300, maxY = -1e300;
    for (const auto &p : corners) {
        minX = std::min(minX, p[0]);
        maxX = std::max(maxX, p[0]);
        minY = std::min(minY, p[1]);
        maxY = std::max(maxY, p[1]);
    }
    const double midX = (std::floor(minX + 1e-9) + std::ceil(maxX - 1e-9)) / 2;
    const double midY = (std::floor(minY + 1e-9) + std::ceil(maxY - 1e-9)) / 2;
    StraightenFrame frame;
    frame.left = midX - w * s / 2;
    frame.right = midX + w * s / 2;
    frame.bottom = midY - h * s / 2;
    frame.top = midY + h * s / 2;
    frame.x0 = int(std::floor(frame.left + 1e-9));
    frame.y0 = int(std::floor(frame.bottom + 1e-9));
    frame.width = std::max(1, int(std::ceil(frame.right - 1e-9)) - frame.x0);
    frame.height = std::max(1, int(std::ceil(frame.top - 1e-9)) - frame.y0);
    return frame;
}

QSize editedSize(const PhotoEdits &edits, QSize size, bool crops)
{
    if (size.isEmpty())
        return size;
    double w = size.width();
    double h = size.height();
    if (edits.straighten != 0) {
        const auto frame = straightenFrame(size, edits.straighten);
        w = frame.width;
        h = frame.height;
    }
    if (edits.rotation % 2 != 0)
        std::swap(w, h);
    if (crops) {
        if (const auto area = cropArea(edits, QSizeF(w, h))) {
            int l, t, r, b;
            area->pixelRect(int(w), int(h), &l, &t, &r, &b);
            return {r - l, b - t};
        }
    }
    return {int(w), int(h)};
}

// MARK: - EditRecipe

EditRecipe::EditRecipe()
    : updatedAt(QDateTime::currentDateTimeUtc())
{
}

QString EditRecipe::formatDate(const QDateTime &date)
{
    // Whole seconds: the Apple app's ISO 8601 decoder does not take fractions.
    return date.toUTC().toString(u"yyyy-MM-dd'T'HH:mm:ss'Z'"_s);
}

QDateTime EditRecipe::parseDate(const QString &text)
{
    QDateTime date = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!date.isValid())
        date = QDateTime::fromString(text, Qt::ISODate);
    return date.isValid() ? date.toUTC() : QDateTime::fromSecsSinceEpoch(0, QTimeZone::UTC);
}

EditRecipe::ParseResult EditRecipe::parse(const QByteArray &json)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return {std::nullopt, ParseError::NotARecipe, 0};
    return parse(document.object());
}

EditRecipe::ParseResult EditRecipe::parse(const QJsonObject &object)
{
    if (object.value(u"format"_s).toString() != format)
        return {std::nullopt, ParseError::NotARecipe, 0};
    int version = 1;
    if (object.contains(u"version"_s)) {
        const auto v = integer(object.value(u"version"_s));
        if (!v)
            return {std::nullopt, ParseError::NotARecipe, 0};
        version = *v;
    }
    if (version > currentVersion)
        return {std::nullopt, ParseError::NewerFormat, version};

    EditRecipe recipe;
    recipe.m_source = object;
    recipe.version = version;
    recipe.updatedAt = object.value(u"updatedAt"_s).isString() ? parseDate(object.value(u"updatedAt"_s).toString())
                                                                : QDateTime::fromSecsSinceEpoch(0, QTimeZone::UTC);
    if (object.value(u"original"_s).isObject()) {
        const auto o = object.value(u"original"_s).toObject();
        if (o.value(u"name"_s).isString()) {
            Original original;
            original.name = o.value(u"name"_s).toString();
            original.etag = o.value(u"etag"_s).toString();
            const auto side = [&o](const char16_t *key) -> std::optional<int> {
                const auto v = integer(o.value(QString::fromUtf16(key)));
                return v && *v > 0 ? v : std::nullopt;
            };
            original.width = side(u"width");
            original.height = side(u"height");
            recipe.original = original;
        }
    }

    PhotoEdits &edits = recipe.edits;
    if (object.value(u"geometry"_s).isObject()) {
        const auto g = object.value(u"geometry"_s).toObject();
        edits.rotation = ((integer(g.value(u"rotation"_s)).value_or(0) % 4) + 4) % 4;
        edits.straighten = clamp(number(g.value(u"straighten"_s)).value_or(0), -45, 45);
        edits.flipped = boolean(g.value(u"flipped"_s)).value_or(false);
        if (g.value(u"aspect"_s).isString())
            edits.aspect = aspectFromName(g.value(u"aspect"_s).toString()).value_or(Aspect::Free);
        edits.aspectLocked = boolean(g.value(u"aspectLocked"_s)).value_or(false);
        if (g.value(u"crop"_s).isObject()) {
            const auto c = g.value(u"crop"_s).toObject();
            edits.crop = CropRect::sanitized({number(c.value(u"x"_s)).value_or(0), number(c.value(u"y"_s)).value_or(0),
                                              number(c.value(u"width"_s)).value_or(1), number(c.value(u"height"_s)).value_or(1)});
        }
    }
    if (object.value(u"adjustments"_s).isObject()) {
        const auto a = object.value(u"adjustments"_s).toObject();
        edits.autoEnhance = boolean(a.value(u"autoEnhance"_s)).value_or(false);
        for (const auto &s : Adjustments::specs()) {
            if (const auto v = number(a.value(QString::fromUtf16(s.name))))
                edits.adjustments.*s.member = clamp(*v, s.minimum, s.maximum);
        }
    }
    if (object.value(u"filter"_s).isString())
        edits.filter = filterFromName(object.value(u"filter"_s).toString()).value_or(Filter::None);
    if (object.value(u"curves"_s).isObject()) {
        const auto curves = object.value(u"curves"_s).toObject();
        for (int channel = 0; channel < 4; ++channel) {
            const auto value = curves.value(ToneCurves::channelName(channel));
            if (!value.isArray())
                continue;
            std::vector<CurvePoint> points;
            for (const auto &pair : value.toArray()) {
                const auto list = pair.toArray();
                if (list.size() < 2)
                    continue;
                const auto px = number(list[0]);
                const auto py = number(list[1]);
                if (px && py)
                    points.push_back({*px, *py});
            }
            edits.curves[channel] = ToneCurve(points);
        }
    }
    if (object.value(u"colorMixer"_s).isObject()) {
        const auto mixer = object.value(u"colorMixer"_s).toObject();
        for (int band = 0; band < ColorMixer::BandCount; ++band) {
            const auto value = mixer.value(ColorMixer::bandName(band));
            if (!value.isObject())
                continue;
            const auto o = value.toObject();
            edits.colorMixer[band] = {clamp(number(o.value(u"hue"_s)).value_or(0), -1, 1),
                                      clamp(number(o.value(u"saturation"_s)).value_or(0), -1, 1),
                                      clamp(number(o.value(u"luminance"_s)).value_or(0), -1, 1)};
        }
    }
    if (object.value(u"masks"_s).isArray()) {
        for (const auto &value : object.value(u"masks"_s).toArray()) {
            const auto o = value.toObject();
            const auto target = maskTargetFromName(o.value(u"target"_s).toString());
            if (!target) {
                // A mask of a kind this version does not know is left out; it is kept when the recipe is rewritten.
                if (value.isObject())
                    recipe.m_unknownMasks.append(value);
                continue;
            }
            MaskAdjustment mask;
            mask.target = *target;
            mask.inverted = boolean(o.value(u"inverted"_s)).value_or(false);
            mask.source = o;
            const auto a = o.value(u"adjustments"_s).toObject();
            for (const auto &s : Adjustments::specs()) {
                if (!s.inMasks)
                    continue;
                if (const auto v = number(a.value(QString::fromUtf16(s.name))))
                    mask.adjustments.*s.member = clamp(*v, s.minimum, s.maximum);
            }
            // Masks beyond the limit and masks without an adjustment this version knows render nothing here; they
            // are kept as they are (another app may know what they do).
            if (!mask.isIdentity() && int(edits.masks.size()) < maximumMasks)
                edits.masks.push_back(mask);
            else
                recipe.m_unknownMasks.append(value);
        }
    }
    if (object.value(u"raw"_s).isObject()) {
        const auto r = object.value(u"raw"_s).toObject();
        // Every number clamped (EDIT-FORMAT §3.1): a recipe can come from anybody who shares an album, and an
        // exposure of 2^200 is infinity in the renderer's floats. Ranges without one in §3.2 are the editor's.
        const auto ranged = [&r](const char16_t *key, double low, double high) -> std::optional<double> {
            if (const auto v = number(r.value(QString::fromUtf16(key))))
                return clamp(*v, low, high);
            return std::nullopt;
        };
        RawAdjustments raw;
        raw.exposure =
            ranged(u"exposure", -RawAdjustments::maximumExposure, RawAdjustments::maximumExposure).value_or(0);
        raw.temperature =
            ranged(u"temperature", RawAdjustments::minimumTemperature, RawAdjustments::maximumTemperature);
        raw.tint = ranged(u"tint", -150, 150);
        raw.highlightRecovery = boolean(r.value(u"highlightRecovery"_s)).value_or(false);
        raw.shadowBoost = ranged(u"shadowBoost", 0, 1).value_or(0);
        raw.noiseReduction = ranged(u"noiseReduction", 0, 1);
        raw.colorNoiseReduction = ranged(u"colorNoiseReduction", 0, 1);
        raw.detail = ranged(u"detail", 0, 1);
        recipe.raw = raw;
    }
    if (object.value(u"live"_s).isObject()) {
        const auto l = object.value(u"live"_s).toObject();
        LiveEffect live;
        const QString effect = l.value(u"effect"_s).toString();
        if (effect == u"live" || effect == u"loop" || effect == u"bounce" || effect == u"longExposure")
            live.effect = effect;
        if (const auto t = number(l.value(u"keyFrameTime"_s)); t && *t >= 0)
            live.keyFrameTime = std::min(*t, LiveEffect::maximumKeyFrameTime);
        recipe.live = live;
    }
    if (object.value(u"retouch"_s).isObject()) {
        int skipped = 0;
        for (const auto &value : object.value(u"retouch"_s).toObject().value(u"strokes"_s).toArray()) {
            const auto stroke =
                int(recipe.retouch.size()) < maximumStrokes ? RetouchStroke::fromJson(value) : std::nullopt;
            if (stroke) {
                recipe.retouch.push_back(*stroke);
            } else if (value.isObject()) {
                recipe.m_unknownStrokes.append(value);
                if (int(recipe.retouch.size()) >= maximumStrokes)
                    ++skipped;
            }
        }
        if (skipped > 0)
            qCWarning(lcEditRecipe) << "recipe has" << skipped << "removed objects beyond" << maximumStrokes
                                    << "- not rendered";
    }
    return {recipe, ParseError::None, version};
}

int EditRecipe::requiredVersion() const
{
    const auto n = edits.normalized();
    const bool v2 = n.adjustments.noiseReduction != 0 || n.adjustments.colorNoiseReduction != 0 || !n.curves.isIdentity() ||
                    !n.colorMixer.isIdentity() || !n.masks.empty() || (raw && (raw->colorNoiseReduction || raw->detail)) ||
                    !retouch.empty() || !m_unknownMasks.isEmpty() || !m_unknownStrokes.isEmpty();
    return v2 ? 2 : 1;
}

bool EditRecipe::isIdentity() const
{
    return edits.isIdentity() && (!raw || raw->isIdentity()) && (!live || live->isIdentity()) && retouch.empty();
}

bool EditRecipe::changesStill() const
{
    return !edits.isIdentity() || (raw && !raw->isIdentity()) || (live && live->changesStill()) || !retouch.empty();
}

bool EditRecipe::operator==(const EditRecipe &other) const
{
    return edits.normalized() == other.edits.normalized() && edits.aspectLocked == other.edits.aspectLocked &&
           raw == other.raw && live == other.live && retouch == other.retouch;
}

QJsonObject EditRecipe::toJsonObject() const
{
    QJsonObject root = m_source;
    root[u"format"_s] = format;
    root[u"version"_s] = requiredVersion();
    root[u"updatedAt"_s] = formatDate(updatedAt);
    if (original) {
        QJsonObject o = m_source.value(u"original"_s).toObject();
        o[u"name"_s] = original->name;
        if (!original->etag.isEmpty())
            o[u"etag"_s] = original->etag;
        else
            o.remove(u"etag"_s);
        if (original->width)
            o[u"width"_s] = *original->width;
        if (original->height)
            o[u"height"_s] = *original->height;
        root[u"original"_s] = o;
    } else {
        root.remove(u"original"_s);
    }

    const PhotoEdits n = edits.normalized();
    QJsonObject geometry = m_source.value(u"geometry"_s).toObject();
    for (const auto *key : {u"rotation", u"straighten", u"flipped", u"aspect", u"aspectLocked", u"crop"})
        geometry.remove(QString::fromUtf16(key));
    if (n.rotation != 0)
        geometry[u"rotation"_s] = n.rotation;
    if (edits.straighten != 0)
        geometry[u"straighten"_s] = edits.straighten;
    if (edits.flipped)
        geometry[u"flipped"_s] = true;
    if (edits.aspect != Aspect::Original)
        geometry[u"aspect"_s] = aspectName(edits.aspect);
    if (edits.aspectLocked)
        geometry[u"aspectLocked"_s] = true;
    if (edits.crop && !edits.crop->isFull()) {
        geometry[u"crop"_s] = QJsonObject{{u"x"_s, edits.crop->x},
                                          {u"y"_s, edits.crop->y},
                                          {u"width"_s, edits.crop->width},
                                          {u"height"_s, edits.crop->height}};
    }
    root[u"geometry"_s] = geometry;

    QJsonObject adjustments = m_source.value(u"adjustments"_s).toObject();
    adjustments.remove(u"autoEnhance"_s);
    if (edits.autoEnhance)
        adjustments[u"autoEnhance"_s] = true;
    for (const auto &s : Adjustments::specs()) {
        const QString name = QString::fromUtf16(s.name);
        adjustments.remove(name);
        if (edits.adjustments.*s.member != s.neutral)
            adjustments[name] = edits.adjustments.*s.member;
    }
    root[u"adjustments"_s] = adjustments;

    if (edits.filter != Filter::None)
        root[u"filter"_s] = filterName(edits.filter);
    else
        root.remove(u"filter"_s);

    QJsonObject curves = m_source.value(u"curves"_s).toObject();
    for (int channel = 0; channel < 4; ++channel) {
        curves.remove(ToneCurves::channelName(channel));
        if (!n.curves[channel].isIdentity()) {
            QJsonArray points;
            for (const auto &p : n.curves[channel].points())
                points.append(QJsonArray{p.x, p.y});
            curves[ToneCurves::channelName(channel)] = points;
        }
    }
    if (curves.isEmpty())
        root.remove(u"curves"_s);
    else
        root[u"curves"_s] = curves;

    QJsonObject mixer = m_source.value(u"colorMixer"_s).toObject();
    for (int band = 0; band < ColorMixer::BandCount; ++band) {
        const QString name = ColorMixer::bandName(band);
        QJsonObject nested = mixer.value(name).toObject();
        nested.remove(u"hue"_s);
        nested.remove(u"saturation"_s);
        nested.remove(u"luminance"_s);
        const auto &a = n.colorMixer[band];
        if (a.hue != 0)
            nested[u"hue"_s] = a.hue;
        if (a.saturation != 0)
            nested[u"saturation"_s] = a.saturation;
        if (a.luminance != 0)
            nested[u"luminance"_s] = a.luminance;
        if (nested.isEmpty())
            mixer.remove(name);
        else
            mixer[name] = nested;
    }
    if (mixer.isEmpty())
        root.remove(u"colorMixer"_s);
    else
        root[u"colorMixer"_s] = mixer;

    QJsonArray masks;
    for (const auto &mask : n.masks) {
        // The mask as it was read, its known keys rewritten (keys of other apps stay, EDIT-FORMAT §7.4).
        QJsonObject o = mask.source;
        o[u"target"_s] = maskTargetName(mask.target);
        if (mask.inverted)
            o[u"inverted"_s] = true;
        else
            o.remove(u"inverted"_s);
        QJsonObject values = mask.source.value(u"adjustments"_s).toObject();
        for (const auto &s : Adjustments::specs()) {
            if (!s.inMasks)
                continue;
            const QString name = QString::fromUtf16(s.name);
            values.remove(name);
            if (mask.adjustments.*s.member != s.neutral)
                values[name] = mask.adjustments.*s.member;
        }
        o[u"adjustments"_s] = values;
        masks.append(o);
    }
    for (const auto &unknown : m_unknownMasks)
        masks.append(unknown);
    if (masks.isEmpty())
        root.remove(u"masks"_s);
    else
        root[u"masks"_s] = masks;

    if (raw && !raw->isIdentity()) {
        QJsonObject r = m_source.value(u"raw"_s).toObject();
        for (const auto *key : {u"exposure", u"temperature", u"tint", u"highlightRecovery", u"shadowBoost",
                                u"noiseReduction", u"colorNoiseReduction", u"detail"})
            r.remove(QString::fromUtf16(key));
        r[u"exposure"_s] = raw->exposure;
        r[u"highlightRecovery"_s] = raw->highlightRecovery;
        r[u"shadowBoost"_s] = raw->shadowBoost;
        if (raw->temperature)
            r[u"temperature"_s] = *raw->temperature;
        if (raw->tint)
            r[u"tint"_s] = *raw->tint;
        if (raw->noiseReduction)
            r[u"noiseReduction"_s] = *raw->noiseReduction;
        if (raw->colorNoiseReduction)
            r[u"colorNoiseReduction"_s] = *raw->colorNoiseReduction;
        if (raw->detail)
            r[u"detail"_s] = *raw->detail;
        root[u"raw"_s] = r;
    } else {
        root.remove(u"raw"_s);
    }

    if (live && !live->isIdentity()) {
        QJsonObject l = m_source.value(u"live"_s).toObject();
        l[u"effect"_s] = live->effect;
        if (live->keyFrameTime)
            l[u"keyFrameTime"_s] = *live->keyFrameTime;
        else
            l.remove(u"keyFrameTime"_s);
        root[u"live"_s] = l;
    } else {
        root.remove(u"live"_s);
    }

    if (!retouch.empty() || !m_unknownStrokes.isEmpty()) {
        QJsonObject r = m_source.value(u"retouch"_s).toObject();
        QJsonArray strokes;
        for (const auto &stroke : retouch)
            strokes.append(stroke.toJson());
        for (const auto &unknown : m_unknownStrokes)
            strokes.append(unknown);
        r[u"strokes"_s] = strokes;
        root[u"retouch"_s] = r;
    } else {
        root.remove(u"retouch"_s);
    }
    return root;
}

QByteArray EditRecipe::toJson(bool compact) const
{
    return QJsonDocument(toJsonObject()).toJson(compact ? QJsonDocument::Compact : QJsonDocument::Indented);
}

QString EditRecipe::renderingDigest() const
{
    EditRecipe stripped = *this;
    stripped.updatedAt = QDateTime::fromSecsSinceEpoch(0, QTimeZone::UTC);
    stripped.original.reset();
    stripped.m_source = {};
    stripped.edits.aspectLocked = false;
    const auto data = QJsonDocument(stripped.toJsonObject()).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).left(6).toHex());
}

EditRecipe EditRecipe::look() const
{
    EditRecipe result;
    result.updatedAt = updatedAt;
    result.edits.autoEnhance = edits.autoEnhance;
    result.edits.filter = edits.filter;
    result.edits.adjustments = edits.adjustments;
    result.edits.curves = edits.curves;
    result.edits.colorMixer = edits.colorMixer;
    result.edits.masks = edits.masks;
    result.raw = raw;
    return result;
}

void EditRecipe::applyLook(const EditRecipe &look, bool developsRaw)
{
    edits.autoEnhance = look.edits.autoEnhance;
    edits.filter = look.edits.filter;
    edits.adjustments = look.edits.adjustments;
    edits.curves = look.edits.curves;
    edits.colorMixer = look.edits.colorMixer;
    edits.masks = look.edits.masks;
    if (developsRaw)
        raw = look.raw;
}

bool EditRecipe::hasLook() const
{
    const EditRecipe l = look();
    return !l.edits.isIdentity() || (l.raw && !l.raw->isIdentity());
}

} // namespace ncp::edit
