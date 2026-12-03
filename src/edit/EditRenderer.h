// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The CPU reference renderer of edit recipes (SPEC §7.15, EDIT-FORMAT §4): float32, QImage in and out, used for the
// grid's and the viewer's renditions, the editor's live preview, export and "Apply edits to the file". The steps run in
// the order of EDIT-FORMAT §4.1: removed objects, noise reduction, auto-enhance, adjustments, curves, colour mixer,
// masks, filter, sharpness, vignette, geometry.
//
// Curves, the colour mixer, noise-reduction radii, the fill of removed objects, the sky mask and the geometry follow
// the format exactly. The Core Image filters the Apple app uses are matched to golden renders made by the Apple app's
// own renderer (tests/fixtures/edit-golden, tools/golden-renders): colour controls, exposure, white balance, the
// sharpening and noise-reduction kernels, the vignette and the straighten frame as measured formulas; vibrance,
// highlights/shadows and the photo effects as fitted tables (EditFittedData). Auto-enhance stays an approximation of
// our own (the format leaves it to each platform).
//
// Ported from photos-apple: PhotosMedia/Editing/PhotoEditing.swift, EditRendering.swift, NoiseReduction.swift,
// EditMasks.swift (sky heuristic), Inpainting.swift (DiffusionFill).

#pragma once

#include "EditRecipe.h"

#include <QImage>

#include <functional>
#include <memory>

namespace ncp::edit {

/// Working picture: gamma-encoded sRGB floats (not clamped while working), three per pixel, row by row from the top.
struct FloatImage
{
    int width = 0;
    int height = 0;
    std::vector<float> rgb;
    /// Alpha per pixel when the input had one; empty otherwise.
    std::vector<float> alpha;

    FloatImage() = default;
    FloatImage(int w, int h)
        : width(w)
        , height(h)
        , rgb(size_t(w) * size_t(h) * 3, 0.0f)
    {
    }
    bool isNull() const { return width <= 0 || height <= 0; }
    float *pixel(int x, int y) { return rgb.data() + (size_t(y) * size_t(width) + size_t(x)) * 3; }
    const float *pixel(int x, int y) const { return rgb.data() + (size_t(y) * size_t(width) + size_t(x)) * 3; }

    static FloatImage fromImage(const QImage &image);
    QImage toImage() const;
    /// Bilinear, area-averaging when shrinking a lot.
    FloatImage scaled(int w, int h) const;
};

/// A grey mask, 0…1, one float per pixel.
struct GrayImage
{
    int width = 0;
    int height = 0;
    std::vector<float> values;
    bool isNull() const { return width <= 0 || height <= 0; }
    GrayImage scaled(int w, int h) const;
};

float srgbToLinear(float value);
float linearToSrgb(float value);

/// Finds the masks of EDIT-FORMAT §4.6 on the picture before any edit. The default provider has the sky heuristic;
/// subject, background and people need the OS's segmentation, which this platform does not offer, so they are not
/// found and "change nothing" (SPEC §7.15).
class MaskProvider
{
public:
    virtual ~MaskProvider() = default;
    /// The mask (white where the target is) at the picture's size; nothing when it is not found.
    virtual std::optional<GrayImage> mask(MaskTarget target, const FloatImage &source) = 0;
    /// The device can look for this kind of mask at all (the editor says why a mask has no effect).
    virtual bool canFind(MaskTarget target) const = 0;
};

class DefaultMaskProvider : public MaskProvider
{
public:
    std::optional<GrayImage> mask(MaskTarget target, const FloatImage &source) override;
    bool canFind(MaskTarget target) const override { return target == MaskTarget::Sky; }
    /// The provider of this platform (EditMaskProviders: the sky everywhere, Windows AI segmentation where present).
    static std::shared_ptr<MaskProvider> shared();
};

struct RenderOptions
{
    /// False for the crop tool: the whole picture, without the crop (and without an aspect preset's area).
    bool crops = true;
    /// The picture is a RAW developed with the recipe's RAW settings already; otherwise they are approximated.
    bool developed = false;
    /// Removed objects are filled in already (the editor fills them once and renders the rest on every change).
    bool skipRetouch = false;
    std::shared_ptr<MaskProvider> masks;
};

class EditRenderer
{
public:
    /// The recipe on a picture of any size (orientation applied), in the order of EDIT-FORMAT §4.1.
    static QImage render(const QImage &input, const EditRecipe &recipe, const RenderOptions &options = {});
    static FloatImage renderFloat(FloatImage image, const EditRecipe &recipe, const RenderOptions &options = {});

    // MARK: Steps (each keeps the picture's size, except the geometry)

    /// RAW settings approximated on a developed picture (EditRendering.approximate): exposure, white balance from
    /// 5500 K, highlights/shadows, noise.
    static void applyRawApproximation(FloatImage &image, const RawAdjustments &raw);
    /// Removed objects, EDIT-FORMAT §4.9 (push–pull fill per stroke).
    static void applyRetouch(FloatImage &image, const std::vector<RetouchStroke> &strokes);
    /// EDIT-FORMAT §4.3: colour first (blurred hue/saturation under the original's luminosity), then luminance.
    static void applyNoiseReduction(FloatImage &image, double luminance, double color);
    /// CINoiseReduction with its own parameters (noise level, sharpness).
    static void denoiseLuminance(FloatImage &image, double noiseLevel, double sharpness);
    /// The platform's auto-enhance (Core Image's autoAdjustmentFilters): levels from the histogram, lifted shadows of
    /// dark pictures, a little vibrance for dull ones. Decided on the picture as it is at this step.
    static void applyAutoEnhance(FloatImage &image);
    /// Exposure, contrast/brightness/saturation, highlights/shadows, vibrance, warmth/tint (and sharpness when
    /// `sharpen`, for masks), in this order.
    static void applyAdjustments(FloatImage &image, const Adjustments &adjustments, bool sharpen);
    static void applyCurves(FloatImage &image, const ToneCurves &curves);
    static void applyColorMixer(FloatImage &image, const ColorMixer &mixer);
    static void applyMasks(FloatImage &image, const std::vector<MaskAdjustment> &masks, const FloatImage &source,
                           MaskProvider *provider);
    static void applyFilter(FloatImage &image, Filter filter);
    static void applySharpness(FloatImage &image, double sharpness);
    static void applyVignette(FloatImage &image, double intensity);
    /// Straighten, quarter turns, mirror, crop (EDIT-FORMAT §4.8).
    static FloatImage applyGeometry(const FloatImage &image, const PhotoEdits &edits, bool crops);

    // MARK: Formulas, per sRGB pixel (public for the tests)

    struct Pixel
    {
        float r = 0, g = 0, b = 0;
    };
    /// CIExposureAdjust: linear RGB × 2^ev.
    static Pixel exposure(Pixel p, double ev);
    /// CIColorControls: saturation as a mix with Rec. 709 luma, contrast around mid grey 0.5, brightness added
    /// (on gamma-encoded values: "mid grey" as every editor shows it).
    static Pixel colorControls(Pixel p, double contrast, double brightness, double saturation);
    /// CIHighlightShadowAdjust: tone mapping of the luma, shadows by a gamma faded out towards the highlights,
    /// highlights (amount 1 − value) compressed by a gamma faded out towards the shadows; colours scaled with it.
    static Pixel highlightShadow(Pixel p, double highlights, double shadows);
    /// CIVibrance: saturation that changes dull colours more than saturated ones and spares skin tones.
    static Pixel vibrance(Pixel p, double amount);
    /// White balance from `neutral` (temperature K, tint) to `target`, as CITemperatureAndTint: Bradford adaptation
    /// between the two whites on the Planckian locus (tint across it, positive = magenta), in linear sRGB.
    static Pixel temperatureTint(Pixel p, double neutralTemperature, double neutralTint, double targetTemperature,
                                 double targetTint);
    /// The 3 × 3 matrix (linear RGB) of `temperatureTint`, row-major.
    static std::array<double, 9> whiteBalanceMatrix(double neutralTemperature, double neutralTint, double targetTemperature,
                                                    double targetTint);
    /// The look of a photo effect (an approximation of Core Image's CIPhotoEffect LUTs).
    static Pixel filter(Pixel p, Filter filter);
    /// The vignette's factor (linear light) at `rho`, the distance from the centre over half the shorter side.
    static double vignetteFactor(double rho, double intensity);
    /// CISharpenLuminance's blur (its default radius 1.69, measured σ 1.70 px).
    static constexpr double sharpenSigma = 1.7015;

    /// EDIT-FORMAT §4.6 sky heuristic on a copy with a long edge of 192 px; nothing when less than 2 % is sky.
    static std::optional<GrayImage> skyMask(const FloatImage &source);
    /// A mask found on a small copy scaled up to `guide`'s size along its edges (CIEdgePreserveUpsampleFilter).
    static GrayImage upsampleMask(const GrayImage &small, const FloatImage &guide);
    /// The basic fill of EDIT-FORMAT §4.9: `image` (side × side) with the pixels where `holes` is set pulled in from
    /// the surroundings (push–pull over an image pyramid).
    static FloatImage pushPullFill(const FloatImage &image, const std::vector<uint8_t> &holes);
    static void gaussianBlur(FloatImage &image, double sigma);
    static void gaussianBlur(GrayImage &image, double sigma);
};

/// Runs `body(firstRow, endRow)` over the rows on the thread pool (the caller works too).
void parallelRows(int height, const std::function<void(int, int)> &body);

} // namespace ncp::edit
