// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditGpuPlan.h"

#include "EditFittedData.h"

#include <QFloat16>

#include <algorithm>
#include <cmath>

namespace ncp::edit {

namespace {
constexpr double pi = 3.14159265358979323846;

// Rows of the atlas; editgpu.frag has the same constants.
constexpr int rowCurves = 0;
constexpr int rowVibrance = 1;
constexpr int rowShadows = 18;
// The highlights of a set of adjustments follow its shadows (17 rows later): 35 for the photo's own.
constexpr int rowMixer = 52;
constexpr int rowFilter = 84;
constexpr int rowVignette = 95;
constexpr int rowMasks = 96;

// Offsets (in floats) of the vec4s after qt_Opacity.
constexpr int uGeomX = 0, uGeomY = 4, uControls = 8, uFlags = 12, uFlags2 = 16, uWb = 20, uMisc = 32, uSkin = 36, uMasks = 48;
constexpr int maskStride = 24;

void setPixel(QImage &image, int x, int y, float r, float g = 0, float b = 0, float a = 1)
{
    auto *line = reinterpret_cast<float *>(image.scanLine(y));
    line[x * 4] = r;
    line[x * 4 + 1] = g;
    line[x * 4 + 2] = b;
    line[x * 4 + 3] = a;
}

/// A 17 × 17 table of highlights/shadows blended for `amount` into rows `row`…`row + 16`.
void writeTone(QImage &atlas, int row, const float *tables, int count, double first, double amount)
{
    constexpr int n = fitted::toneSize;
    // Not std::clamp: a NaN amount must not become a table index.
    const double raw = (amount - first) / 0.125;
    const double position = raw > 0 ? std::min(raw, double(count - 1)) : 0.0;
    const int index = std::min(count - 2, int(position));
    const float f = float(position - index);
    const float *a = tables + size_t(index) * n * n;
    const float *b = a + n * n;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            setPixel(atlas, j, row + i, a[i * n + j] + (b[i * n + j] - a[i * n + j]) * f);
}

/// Uniforms of one set of adjustments (the photo's or a mask's) and its tone tables at `toneRow`.
void writeAdjustments(const Adjustments &a, float *controls, float *flags, float *balance, float *wb, QImage &atlas, int toneRow)
{
    controls[0] = float(std::exp2(a.exposure));
    controls[1] = float(a.contrast);
    controls[2] = float(a.brightness);
    controls[3] = float(a.saturation);
    flags[0] = a.exposure != 0 ? 1 : 0;
    flags[1] = (a.contrast != 1 || a.brightness != 0 || a.saturation != 1) ? 1 : 0;
    int tone = 0;
    if (a.shadows != 0) {
        tone |= 1;
        writeTone(atlas, toneRow, fitted::shadowTables, 17, -1, a.shadows);
    }
    if (a.highlights != 1) {
        tone |= 2;
        writeTone(atlas, toneRow + 17, fitted::highlightTables, 9, 0, a.highlights);
    }
    flags[2] = float(tone);
    flags[3] = float(a.vibrance);
    *balance = (a.warmth != 0 || a.tint != 0) ? 1 : 0;
    const auto m = EditRenderer::whiteBalanceMatrix(6500, 0, 6500 - a.warmth * 2000, a.tint * 50);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c)
            wb[r * 4 + c] = float(m[size_t(r * 3 + c)]);
        wb[r * 4 + 3] = 0;
    }
}
} // namespace

bool EditGpuPlan::supports(const EditRecipe &recipe)
{
    int masks = 0;
    for (const auto &mask : recipe.edits.masks)
        masks += mask.isIdentity() ? 0 : 1;
    return masks <= maximumMasks;
}

FloatImage EditGpuPlan::sourceStage(const FloatImage &picture, const EditRecipe &recipe)
{
    FloatImage image = picture;
    if (recipe.raw && !recipe.raw->isIdentity())
        EditRenderer::applyRawApproximation(image, *recipe.raw);
    const auto &a = recipe.edits.adjustments;
    EditRenderer::applyNoiseReduction(image, a.noiseReduction, a.colorNoiseReduction);
    if (recipe.edits.autoEnhance)
        EditRenderer::applyAutoEnhance(image);
    EditRenderer::applySharpness(image, a.sharpness);
    return image;
}

bool EditGpuPlan::sameSourceStage(const EditRecipe &a, const EditRecipe &b)
{
    const auto &x = a.edits.adjustments;
    const auto &y = b.edits.adjustments;
    return a.raw == b.raw && a.retouch == b.retouch && a.edits.autoEnhance == b.edits.autoEnhance &&
           x.noiseReduction == y.noiseReduction && x.colorNoiseReduction == y.colorNoiseReduction && x.sharpness == y.sharpness;
}

QImage EditGpuPlan::textureImage(const FloatImage &image)
{
    if (image.isNull())
        return {};
    // Half floats keep values beyond 0…1 (a RAW pushed up) and the CPU stage's precision.
    QImage result(image.width, image.height, QImage::Format_RGBA16FPx4);
    const bool hasAlpha = !image.alpha.empty();
    for (int y = 0; y < image.height; ++y) {
        auto *line = reinterpret_cast<qfloat16 *>(result.scanLine(y));
        const float *in = image.pixel(0, y);
        for (int x = 0; x < image.width; ++x) {
            line[x * 4] = qfloat16(in[x * 3]);
            line[x * 4 + 1] = qfloat16(in[x * 3 + 1]);
            line[x * 4 + 2] = qfloat16(in[x * 3 + 2]);
            line[x * 4 + 3] = qfloat16(hasAlpha ? image.alpha[size_t(y) * size_t(image.width) + size_t(x)] : 1.0f);
        }
    }
    return result;
}

EditGpuPlan::EditGpuPlan(const EditRecipe &recipe, QSize sourceSize, bool crops, const FloatImage &maskSource, MaskProvider *masks)
    : m_atlas(atlasWidth, atlasRows, QImage::Format_RGBA32FPx4)
{
    m_atlas.fill(Qt::transparent);
    const PhotoEdits &edits = recipe.edits;
    const double w = std::max(1, sourceSize.width()), h = std::max(1, sourceSize.height());
    float *u = m_uniforms.data();

    // Geometry: output uv → source uv (EDIT-FORMAT §4.8 backwards: crop, mirror, turns, straighten).
    const double angle = edits.straighten * pi / 180;
    const double c = std::cos(angle), sn = std::sin(angle);
    const StraightenFrame frame = straightenFrame(sourceSize, edits.straighten);
    const bool straightened = edits.straighten != 0;
    const double ws = straightened ? frame.width : w, hs = straightened ? frame.height : h;
    const int turns = ((edits.rotation % 4) + 4) % 4;
    const double wt = turns % 2 ? hs : ws, ht = turns % 2 ? ws : hs;
    // The crop in whole pixels, as the CPU cuts it.
    int left = 0, top = 0, right = int(std::lround(wt)), bottom = int(std::lround(ht));
    if (crops) {
        if (const auto area = cropArea(edits, QSizeF(wt, ht)))
            area->pixelRect(int(std::lround(wt)), int(std::lround(ht)), &left, &top, &right, &bottom);
    }
    const auto map = [&](double uu, double vv) -> QPointF {
        double xg = left + uu * (right - left), yg = top + vv * (bottom - top);
        if (edits.flipped)
            xg = wt - xg;
        double xs = xg, ys = yg;
        switch (turns) {
        case 1: xs = yg; ys = hs - xg; break;
        case 2: xs = ws - xg; ys = hs - yg; break;
        case 3: xs = ws - yg; ys = xg; break;
        default: break;
        }
        if (!straightened)
            return {xs / w, ys / h};
        // The straightened frame in Core Image's coordinates (y up), turned back by −a, then y down again.
        const double X = frame.x0 + xs, Y = frame.y0 + frame.height - ys;
        return {(X * c + Y * sn) / w, (h - (-X * sn + Y * c)) / h};
    };
    const QPointF o = map(0, 0), ux = map(1, 0), vy = map(0, 1);
    m_geometry = QTransform(ux.x() - o.x(), ux.y() - o.y(), vy.x() - o.x(), vy.y() - o.y(), o.x(), o.y());
    u[uGeomX] = float(ux.x() - o.x());
    u[uGeomX + 1] = float(vy.x() - o.x());
    u[uGeomX + 2] = float(o.x());
    u[uGeomY] = float(ux.y() - o.y());
    u[uGeomY + 1] = float(vy.y() - o.y());
    u[uGeomY + 2] = float(o.y());
    m_outputSize = editedSize(edits, sourceSize, crops);

    // The photo's adjustments.
    writeAdjustments(edits.adjustments, u + uControls, u + uFlags, u + uFlags2, u + uWb, m_atlas, rowShadows);
    // Curves (1024 levels) and the colour mixer (32³ as 1024 × 32: r + 32 g, row b).
    if (!edits.curves.isIdentity()) {
        u[uFlags2 + 1] = 1;
        const auto table = edits.curves.table();
        for (int i = 0; i < ToneCurves::tableSize; ++i)
            setPixel(m_atlas, i, rowCurves, table[size_t(i) * 3], table[size_t(i) * 3 + 1], table[size_t(i) * 3 + 2]);
    }
    if (!edits.colorMixer.isIdentity()) {
        u[uFlags2 + 2] = 1;
        const auto cube = edits.colorMixer.cube();
        constexpr int n = ColorMixer::cubeSize;
        for (int b = 0; b < n; ++b)
            for (int g = 0; g < n; ++g)
                for (int r = 0; r < n; ++r) {
                    const size_t i = ((size_t(b) * n + size_t(g)) * n + size_t(r)) * 3;
                    setPixel(m_atlas, r + n * g, rowMixer + b, cube[i], cube[i + 1], cube[i + 2]);
                }
    }
    u[uFlags2 + 3] = float(int(edits.filter));
    // Constant tables: vibrance (17 × 33), the photo effects (11 rows × 121 each, side by side), the vignette.
    for (int i = 0; i < fitted::vibranceAmounts; ++i)
        for (int j = 0; j < fitted::vibranceSamples; ++j)
            setPixel(m_atlas, j, rowVibrance + i, fitted::vibranceCurve[i * fitted::vibranceSamples + j]);
    if (edits.filter != Filter::None) {
        constexpr int n = fitted::lutSize;
        const float *lut = fitted::filterLuts + size_t(int(edits.filter) - 1) * n * n * n * 3;
        const int column = (int(edits.filter) - 1) * n * n;
        for (int b = 0; b < n; ++b)
            for (int g = 0; g < n; ++g)
                for (int r = 0; r < n; ++r) {
                    const size_t i = ((size_t(b) * n + size_t(g)) * n + size_t(r)) * 3;
                    setPixel(m_atlas, column + r + n * g, rowFilter + b, lut[i], lut[i + 1], lut[i + 2]);
                }
    }
    for (int i = 0; i < fitted::vignetteSamples; ++i)
        setPixel(m_atlas, i, rowVignette, fitted::vignetteProfile[i]);
    u[uMisc] = float(edits.adjustments.vignette);
    u[uMisc + 2] = float(w);
    u[uMisc + 3] = float(h);
    for (int i = 0; i < 12; ++i)
        u[uSkin + i] = fitted::vibranceSkin[i];

    // Masks: found on the picture before any edit, scaled to the source, one per channel.
    m_maskImage = QImage(1, 1, QImage::Format_RGBA8888);
    m_maskImage.fill(Qt::transparent);
    int count = 0;
    if (masks && !maskSource.isNull()) {
        for (const auto &mask : edits.masks) {
            if (mask.isIdentity() || count >= maximumMasks)
                continue;
            std::optional<GrayImage> found;
            bool invert = mask.inverted;
            if (mask.target == MaskTarget::Background) {
                if (!masks->canFind(MaskTarget::Subject))
                    continue;
                found = masks->mask(MaskTarget::Subject, maskSource);
                invert = !invert;
                if (!found)
                    found = GrayImage{1, 1, {0.0f}};
            } else {
                found = masks->mask(mask.target, maskSource);
            }
            if (!found)
                continue;
            if (count == 0) {
                m_maskImage = QImage(int(w), int(h), QImage::Format_RGBA8888);
                m_maskImage.fill(Qt::transparent);
            }
            const GrayImage scaled = found->scaled(int(w), int(h));
            for (int y = 0; y < int(h); ++y) {
                uchar *line = m_maskImage.scanLine(y);
                for (int x = 0; x < int(w); ++x)
                    line[x * 4 + count] = uchar(std::clamp(scaled.values[size_t(y) * size_t(w) + size_t(x)], 0.0f, 1.0f) * 255 + 0.5f);
            }
            float *m = u + uMasks + count * maskStride;
            const int toneRow = rowMasks + 34 * count;
            writeAdjustments(mask.adjustments, m, m + 4, m + 8, m + 12, m_atlas, toneRow);
            m[9] = invert ? 1 : 0;
            m[10] = float(count);
            m[11] = float(toneRow);
            ++count;
        }
    }
    u[uMisc + 1] = float(count);
}

} // namespace ncp::edit
