// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "edit/EditRecipe.h"
#include "edit/EditFiles.h"
#include "edit/EditRenderer.h"
#include "edit/RecipeSync.h"
#include "store/AccountStore.h"

#include <QBuffer>
#include <QColorSpace>
#include <QTemporaryDir>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

#include <cmath>
#include <limits>

using namespace ncp::edit;
using namespace Qt::StringLiterals;

namespace {
QByteArray fixture(const char *name)
{
    QFile file(QFINDTESTDATA(QString::fromLatin1("fixtures/") + QString::fromLatin1(name)));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

EditRecipe recipeFrom(const char *name)
{
    const auto result = EditRecipe::parse(fixture(name));
    if (!result.recipe)
        qFatal("fixture %s is not a recipe", name);
    return *result.recipe;
}

double srgbToLinearRef(double v)
{
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double linearToSrgbRef(double v)
{
    return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055;
}

QImage solid(int w, int h, QColor color)
{
    QImage image(w, h, QImage::Format_RGBX8888);
    image.fill(color);
    return image;
}

QColor at(const QImage &image, int x, int y)
{
    return image.pixelColor(x, y);
}
} // namespace

class TestEdit : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MARK: Format

    void parsesEveryField()
    {
        const auto r = recipeFrom("edit-recipe-v2.json");
        QCOMPARE(r.version, 2);
        QCOMPARE(EditRecipe::formatDate(r.updatedAt), u"2026-11-26T10:00:00Z"_s);
        QVERIFY(r.original);
        QCOMPARE(r.original->name, u"IMG_1234.HEIC"_s);
        QCOMPARE(r.original->width.value_or(0), 4032);
        QCOMPARE(r.edits.rotation, 1);
        QCOMPARE(r.edits.straighten, 2.5);
        QVERIFY(r.edits.flipped);
        QCOMPARE(r.edits.aspect, Aspect::FourThree);
        QVERIFY(r.edits.aspectLocked);
        QVERIFY(r.edits.crop);
        QCOMPARE(r.edits.crop->x, 0.1);
        QCOMPARE(r.edits.crop->width, 0.8);
        QVERIFY(r.edits.autoEnhance);
        QCOMPARE(r.edits.adjustments.exposure, 0.4);
        QCOMPARE(r.edits.adjustments.contrast, 1.1);
        QCOMPARE(r.edits.adjustments.noiseReduction, 0.3);
        QCOMPARE(r.edits.adjustments.colorNoiseReduction, 0.5);
        QCOMPARE(r.edits.curves[ToneCurves::Rgb].points().size(), size_t(4));
        QCOMPARE(r.edits.curves[ToneCurves::Blue].points().front().y, 0.05);
        QVERIFY(r.edits.curves[ToneCurves::Red].isIdentity());
        QCOMPARE(r.edits.colorMixer[ColorMixer::Blue].saturation, 0.3);
        QCOMPARE(r.edits.colorMixer[ColorMixer::Blue].luminance, -0.2);
        QCOMPARE(r.edits.colorMixer[ColorMixer::Orange].hue, -0.1);
        // The mask of an unknown target is left out, the others apply.
        QCOMPARE(r.edits.masks.size(), size_t(2));
        QCOMPARE(r.edits.masks[0].target, MaskTarget::Sky);
        QCOMPARE(r.edits.masks[0].adjustments.exposure, -0.4);
        QCOMPARE(r.edits.masks[1].target, MaskTarget::People);
        QVERIFY(r.edits.masks[1].inverted);
        QCOMPARE(r.edits.filter, Filter::Noir);
        QVERIFY(r.raw);
        QCOMPARE(r.raw->temperature.value_or(0), 5200.0);
        QVERIFY(r.raw->highlightRecovery);
        QCOMPARE(r.raw->detail.value_or(0), 0.6);
        QVERIFY(r.live);
        QCOMPARE(r.live->effect, u"bounce"_s);
        QCOMPARE(r.live->keyFrameTime.value_or(0), 1.2);
        // Unknown stroke kinds are skipped, the others kept.
        QCOMPARE(r.retouch.size(), size_t(2));
        QCOMPARE(r.retouch[0].kind, RetouchStroke::Kind::Brush);
        QCOMPARE(r.retouch[0].radius, 0.02);
        QCOMPARE(r.retouch[1].kind, RetouchStroke::Kind::Area);
        QCOMPARE(r.retouch[1].cells(), (std::vector<uint8_t>{0, 255, 255, 0, 0, 0, 255, 255}));
        QCOMPARE(r.retouch[1].grow, 0.006);
        QCOMPARE(r.requiredVersion(), 2);
    }

    void roundTripKeepsUnknownKeys()
    {
        const auto r = recipeFrom("edit-recipe-v2.json");
        const auto written = r.toJsonObject();
        QCOMPARE(written.value(u"futureTopLevel"_s).toObject().value(u"anything"_s).toArray().size(), 3);
        QCOMPARE(written.value(u"geometry"_s).toObject().value(u"perspective"_s).toObject().value(u"h"_s).toDouble(), 0.2);
        QCOMPARE(written.value(u"adjustments"_s).toObject().value(u"clarity"_s).toDouble(), 0.7);
        QCOMPARE(written.value(u"curves"_s).toObject().value(u"luminance"_s).toArray().size(), 2);
        QCOMPARE(written.value(u"colorMixer"_s).toObject().value(u"teal"_s).toObject().value(u"hue"_s).toDouble(), 0.5);
        QCOMPARE(written.value(u"original"_s).toObject().value(u"futureOriginalKey"_s).toInt(), 7);
        // The unknown mask and stroke are kept (after the known ones).
        const auto masks = written.value(u"masks"_s).toArray();
        QCOMPARE(masks.size(), 3);
        QCOMPARE(masks[2].toObject().value(u"target"_s).toString(), u"pets"_s);
        QCOMPARE(written.value(u"retouch"_s).toObject().value(u"strokes"_s).toArray().size(), 3);

        const auto again = EditRecipe::parse(r.toJson());
        QVERIFY(again.recipe);
        QVERIFY(*again.recipe == r);
        QCOMPARE(again.recipe->renderingDigest(), r.renderingDigest());
        QCOMPARE(again.recipe->toJsonObject(), written);
    }

    void changedValuesAreRewritten()
    {
        auto r = recipeFrom("edit-recipe-v2.json");
        r.edits.adjustments.exposure = 0;
        r.edits.filter = Filter::None;
        r.edits.colorMixer = ColorMixer();
        const auto written = r.toJsonObject();
        QVERIFY(!written.value(u"adjustments"_s).toObject().contains(u"exposure"_s));
        QVERIFY(!written.contains(u"filter"_s));
        // Only the unknown range is left in the mixer.
        QCOMPARE(written.value(u"colorMixer"_s).toObject().keys(), QStringList{u"teal"_s});
    }

    void newerFormatIsNotApplied()
    {
        const auto result = EditRecipe::parse(R"({"format":"nextcloud-photos-edit","version":3,"geometry":{"rotation":1}})");
        QVERIFY(!result.recipe);
        QCOMPARE(result.error, EditRecipe::ParseError::NewerFormat);
        QCOMPARE(result.version, 3);
        QCOMPARE(EditRecipe::parse(R"({"format":"something-else","version":1})").error, EditRecipe::ParseError::NotARecipe);
        QCOMPARE(EditRecipe::parse("not json").error, EditRecipe::ParseError::NotARecipe);
    }

    void brokenValuesFallBackAndClamp()
    {
        const auto r = recipeFrom("edit-recipe-broken.json");
        QCOMPARE(r.edits.rotation, 1);
        QCOMPARE(r.edits.straighten, 45.0);
        QVERIFY(!r.edits.flipped);
        QCOMPARE(r.edits.aspect, Aspect::Free);
        QVERIFY(r.edits.crop);
        QCOMPARE(r.edits.crop->x, 0.0);
        QCOMPARE(r.edits.crop->width, CropRect::minimumSide);
        QCOMPARE(r.edits.crop->y, 0.5);
        QCOMPARE(r.edits.crop->height, 0.5);
        QCOMPARE(r.edits.adjustments.exposure, 2.0);
        QCOMPARE(r.edits.adjustments.contrast, 1.0);
        QCOMPARE(r.edits.adjustments.saturation, 1.0);
        QCOMPARE(r.edits.adjustments.vibrance, -1.0);
        QCOMPARE(r.edits.adjustments.sharpness, 1.5);
        QCOMPARE(r.edits.filter, Filter::None);
        QVERIFY(r.edits.curves[ToneCurves::Rgb].isIdentity());
        const auto &red = r.edits.curves[ToneCurves::Red].points();
        QCOMPARE(red.size(), size_t(3));
        QCOMPARE(red[1].x, 0.505);
        QCOMPARE(red[1].y, 0.7);
        QCOMPARE(r.edits.colorMixer[ColorMixer::Red].hue, 1.0);
        QCOMPARE(r.edits.colorMixer[ColorMixer::Red].saturation, 0.0);
        QVERIFY(r.live && r.live->isIdentity());
        // Fractions of a second are read.
        QCOMPARE(r.updatedAt.toMSecsSinceEpoch() % 1000, 250);
    }

    void hostileNumbersAreClampedAndRenderSafely()
    {
        // A recipe from a shared album: every number far out of range. 2^200 is infinity as a float; before the
        // clamps the renderer turned it into NaN and NaN into a negative table index.
        const auto parsed = EditRecipe::parse(QByteArray(R"({"format":"nextcloud-photos-edit","version":2,
            "original":{"name":"a.jpg","width":-5,"height":0},
            "adjustments":{"exposure":200,"highlights":-1e300,"shadows":1e300,"vibrance":1e308,"tint":-1e308},
            "masks":[{"target":"sky","adjustments":{"exposure":1e300,"shadows":-1e300}}],
            "colorMixer":{"red":{"hue":1e300,"saturation":-1e300,"luminance":1e300}},
            "curves":{"rgb":[[-1e300,1e300],[1e300,-1e300]]},
            "raw":{"exposure":200,"temperature":1e300,"tint":-1e300,"shadowBoost":1e300,"noiseReduction":-3,
                   "colorNoiseReduction":7,"detail":-7},
            "live":{"keyFrameTime":1e300}})"));
        QVERIFY(parsed.recipe);
        const EditRecipe &r = *parsed.recipe;
        QCOMPARE(r.edits.adjustments.exposure, 2.0);
        QCOMPARE(r.edits.adjustments.highlights, 0.0);
        QCOMPARE(r.edits.adjustments.shadows, 1.0);
        QCOMPARE(r.edits.adjustments.vibrance, 1.0);
        QCOMPARE(r.edits.adjustments.tint, -1.0);
        QCOMPARE(r.edits.masks.size(), size_t(1));
        QCOMPARE(r.edits.masks[0].adjustments.exposure, 2.0);
        QCOMPARE(r.edits.masks[0].adjustments.shadows, -1.0);
        QCOMPARE(r.edits.colorMixer[ColorMixer::Red].hue, 1.0);
        QCOMPARE(r.edits.colorMixer[ColorMixer::Red].saturation, -1.0);
        QVERIFY(r.raw);
        QCOMPARE(r.raw->exposure, RawAdjustments::maximumExposure);
        QCOMPARE(r.raw->temperature.value_or(0), RawAdjustments::maximumTemperature);
        QCOMPARE(r.raw->tint.value_or(0), -150.0);
        QCOMPARE(r.raw->shadowBoost, 1.0);
        QCOMPARE(r.raw->noiseReduction.value_or(-1), 0.0);
        QCOMPARE(r.raw->colorNoiseReduction.value_or(-1), 1.0);
        QCOMPARE(r.raw->detail.value_or(-1), 0.0);
        QVERIFY(r.live);
        QCOMPARE(r.live->keyFrameTime.value_or(0), LiveEffect::maximumKeyFrameTime);
        QVERIFY(r.original);
        QVERIFY(!r.original->width && !r.original->height);

        // Renders (the RAW approximation included) without crashing, every pixel a real colour.
        QImage input = solid(48, 40, QColor(120, 160, 210));
        for (int x = 0; x < 48; ++x)
            input.setPixelColor(x, 30, QColor(255, 255, 255));
        const QImage out = EditRenderer::render(input, r);
        QCOMPARE(out.size(), input.size());

        // The renderer on its own takes values a recipe never holds (an editor bug, a new caller) without reading
        // outside its tables.
        EditRecipe direct;
        direct.edits.adjustments.exposure = 200;
        direct.edits.adjustments.shadows = 0.5;
        direct.edits.adjustments.highlights = 0.5;
        direct.edits.adjustments.vibrance = 0.5;
        direct.edits.filter = Filter::Noir;
        direct.edits.colorMixer[ColorMixer::Blue].saturation = 0.5;
        direct.edits.curves[ToneCurves::Rgb] = ToneCurve({{0, 0.1}, {1, 0.9}});
        const QImage hot = EditRenderer::render(input, direct);
        QCOMPARE(hot.size(), input.size());
        FloatImage nan(4, 4);
        std::fill(nan.rgb.begin(), nan.rgb.end(), std::numeric_limits<float>::quiet_NaN());
        EditRenderer::applyAdjustments(nan, direct.edits.adjustments, true);
        EditRenderer::applyCurves(nan, direct.edits.curves);
        EditRenderer::applyColorMixer(nan, direct.edits.colorMixer);
        EditRenderer::applyFilter(nan, Filter::Noir);
        QCOMPARE(at(nan.toImage(), 1, 1).alpha(), 255);
        QCOMPARE(EditRenderer::filter({std::nanf(""), 0.5f, 0.5f}, Filter::Mono).r,
                 EditRenderer::filter({0, 0.5f, 0.5f}, Filter::Mono).r);
    }

    void tooManyStrokesAreKeptButNotRendered()
    {
        // Built by append: some compilers read `QJsonArray{QJsonArray{...}}` as a copy, not a nested array.
        QJsonArray onePoint;
        onePoint.append(QJsonArray{0.5, 0.5});
        QJsonArray strokes;
        for (int i = 0; i < EditRecipe::maximumStrokes + 5; ++i)
            strokes.append(QJsonObject{{u"brush"_s, QJsonObject{{u"radius"_s, 0.01}, {u"points"_s, onePoint}}}});
        // An area bitmap larger than the format allows, and a brush with too many points: kept, not rendered.
        strokes.append(QJsonObject{
            {u"area"_s, QJsonObject{{u"width"_s, 1000}, {u"height"_s, 1000}, {u"runs"_s, QJsonArray{1000000}}}}});
        QJsonArray points;
        for (int i = 0; i <= RetouchStroke::maximumBrushPoints; ++i)
            points.append(QJsonArray{0.1, 0.1});
        QJsonArray few{
            QJsonObject{{u"area"_s, QJsonObject{{u"width"_s, 1000}, {u"height"_s, 1}, {u"runs"_s, QJsonArray{1000}}}}},
            QJsonObject{{u"brush"_s, QJsonObject{{u"radius"_s, 0.01}, {u"points"_s, points}}}}};
        const QJsonObject root{
            {u"format"_s, EditRecipe::format}, {u"version"_s, 2}, {u"retouch"_s, QJsonObject{{u"strokes"_s, strokes}}}};
        const auto many = EditRecipe::parse(root);
        QVERIFY(many.recipe);
        QCOMPARE(int(many.recipe->retouch.size()), EditRecipe::maximumStrokes);
        // Nothing is lost when the recipe is written again.
        QCOMPARE(many.recipe->toJsonObject().value(u"retouch"_s).toObject().value(u"strokes"_s).toArray().size(),
                 strokes.size());

        const QJsonObject other{
            {u"format"_s, EditRecipe::format}, {u"version"_s, 2}, {u"retouch"_s, QJsonObject{{u"strokes"_s, few}}}};
        const auto oversized = EditRecipe::parse(other);
        QVERIFY(oversized.recipe);
        QVERIFY(oversized.recipe->retouch.empty());
        QCOMPARE(oversized.recipe->toJsonObject().value(u"retouch"_s).toObject().value(u"strokes"_s).toArray().size(),
                 2);

        // Overlapping strokes are filled again together (grown together when they grow alike): the same result as
        // one stroke covering them.
        QImage input = solid(200, 150, QColor(90, 140, 200));
        for (int y = 70; y < 80; ++y)
            for (int x = 85; x < 115; ++x)
                input.setPixelColor(x, y, Qt::black);
        EditRecipe overlapping;
        RetouchStroke dot;
        dot.radius = 0.06;
        for (const double x : {0.46, 0.5, 0.54}) {
            dot.points = {{x, 0.5}};
            overlapping.retouch.push_back(dot);
        }
        const QImage out = EditRenderer::render(input, overlapping);
        for (const int x : {88, 100, 112}) {
            QVERIFY(std::abs(at(out, x, 75).red() - 90) <= 3);
            QVERIFY(std::abs(at(out, x, 75).blue() - 200) <= 3);
        }
    }

    void masksKeepWhatThisVersionDoesNotKnow()
    {
        QJsonArray masks;
        masks.append(QJsonObject{{u"target"_s, u"sky"_s},
                                 {u"feather"_s, 0.3},
                                 {u"adjustments"_s, QJsonObject{{u"exposure"_s, -0.4}, {u"clarity"_s, 0.5}}}});
        // No adjustment this version knows: renders nothing here, kept for the app that knows `clarity`.
        masks.append(QJsonObject{{u"target"_s, u"people"_s}, {u"adjustments"_s, QJsonObject{{u"clarity"_s, 0.2}}}});
        for (int i = 0; i < EditRecipe::maximumMasks; ++i)
            masks.append(QJsonObject{{u"target"_s, u"subject"_s},
                                     {u"adjustments"_s, QJsonObject{{u"exposure"_s, 0.01 * (i + 1)}}}});
        const QJsonObject root{{u"format"_s, EditRecipe::format}, {u"version"_s, 2}, {u"masks"_s, masks}};
        auto parsed = EditRecipe::parse(root);
        QVERIFY(parsed.recipe);
        EditRecipe &r = *parsed.recipe;
        QCOMPARE(int(r.edits.masks.size()), EditRecipe::maximumMasks);
        // The user changes the first mask: its unknown keys stay, inside and outside its adjustments.
        r.edits.masks[0].adjustments.exposure = -0.8;
        r.edits.masks[0].inverted = true;
        const auto written = r.toJsonObject().value(u"masks"_s).toArray();
        QCOMPARE(written.size(), masks.size());
        const QJsonObject first = written[0].toObject();
        QCOMPARE(first.value(u"feather"_s).toDouble(), 0.3);
        QCOMPARE(first.value(u"inverted"_s).toBool(), true);
        QCOMPARE(first.value(u"adjustments"_s).toObject().value(u"clarity"_s).toDouble(), 0.5);
        QCOMPARE(first.value(u"adjustments"_s).toObject().value(u"exposure"_s).toDouble(), -0.8);
        // The mask this version cannot render and the one beyond the limit are written back unchanged.
        QVERIFY(written.contains(masks[1]));
        QVERIFY(written.contains(masks[masks.size() - 1]));
        // A look copied into a preset or another photo carries the unknown keys too.
        EditRecipe target;
        target.applyLook(r.look(), false);
        QCOMPARE(target.toJsonObject().value(u"masks"_s).toArray()[0].toObject().value(u"feather"_s).toDouble(), 0.3);
    }

    void writesTheLowestVersionAndOnlyChanges()
    {
        EditRecipe r;
        r.updatedAt = QDateTime::fromString(u"2026-11-26T09:00:00.789Z"_s, Qt::ISODateWithMs);
        r.edits.rotation = 1;
        const auto json = r.toJsonObject();
        QCOMPARE(json.value(u"version"_s).toInt(), 1);
        QCOMPARE(json.value(u"format"_s).toString(), u"nextcloud-photos-edit"_s);
        // Whole seconds: the Apple app does not read fractions.
        QCOMPARE(json.value(u"updatedAt"_s).toString(), u"2026-11-26T09:00:00Z"_s);
        QCOMPARE(json.value(u"geometry"_s).toObject(), (QJsonObject{{u"rotation"_s, 1}}));
        QCOMPARE(json.value(u"adjustments"_s).toObject(), QJsonObject());
        QVERIFY(!json.contains(u"curves"_s));
        QVERIFY(!json.contains(u"masks"_s));
        QVERIFY(r.edits.changesOnlyGeometry());

        r.edits.curves[ToneCurves::Rgb] = ToneCurve({{0, 0}, {0.5, 0.6}, {1, 1}});
        QCOMPARE(r.requiredVersion(), 2);
        r.edits.curves = ToneCurves();
        r.edits.masks.push_back({MaskTarget::Sky, false, {}}); // a mask without adjustments is no mask
        QCOMPARE(r.requiredVersion(), 1);
        QVERIFY(!r.toJsonObject().contains(u"masks"_s));
    }

    void digestFollowsTheRenderingOnly()
    {
        EditRecipe a;
        a.edits.adjustments.exposure = 0.5;
        EditRecipe b = a;
        b.updatedAt = a.updatedAt.addSecs(3600);
        b.original = EditRecipe::Original{u"x.jpg"_s, u"e"_s, 1, 1};
        QCOMPARE(a.renderingDigest(), b.renderingDigest());
        QCOMPARE(a.renderingDigest().size(), 12);
        b.edits.adjustments.exposure = 0.6;
        QVERIFY(a.renderingDigest() != b.renderingDigest());
    }

    void looksAreCopiedWithoutGeometry()
    {
        auto source = recipeFrom("edit-recipe-v2.json");
        EditRecipe target;
        target.edits.rotation = 2;
        target.edits.crop = CropRect{0.2, 0.2, 0.5, 0.5};
        target.applyLook(source.look(), false);
        QCOMPARE(target.edits.rotation, 2);
        QCOMPARE(target.edits.crop->x, 0.2);
        QCOMPARE(target.edits.filter, Filter::Noir);
        QCOMPARE(target.edits.adjustments.exposure, 0.4);
        QCOMPARE(target.edits.masks.size(), size_t(2));
        QVERIFY(!target.raw);
        QVERIFY(target.retouch.empty());
        target.applyLook(source.look(), true);
        QVERIFY(target.raw);
    }

    void cropFollowsTurnsAndMirror()
    {
        PhotoEdits e;
        e.crop = CropRect{0.1, 0.2, 0.3, 0.4};
        e.rotate(true);
        QCOMPARE(e.rotation, 1);
        QCOMPARE(e.crop->x, 1 - 0.6);
        QCOMPARE(e.crop->y, 0.1);
        QCOMPARE(e.crop->width, 0.4);
        e.rotate(false);
        QCOMPARE(e.rotation, 0);
        QVERIFY(std::abs(e.crop->x - 0.1) < 1e-12 && std::abs(e.crop->y - 0.2) < 1e-12);
        e.flip();
        QVERIFY(e.flipped);
        QVERIFY(std::abs(e.crop->x - 0.6) < 1e-12);
        // On a mirrored picture a turn to the right is a turn to the left underneath.
        e.rotate(true);
        QCOMPARE(e.rotation, 3);
        const auto dragged = CropRect{}.dragged(CropRect::Handle::BottomRight, -0.5, -0.5, 1.0, QSizeF(400, 200));
        QVERIFY(std::abs(dragged.pixelAspect(QSizeF(400, 200)) - 1.0) < 1e-9);
    }

    // MARK: Curves (EDIT-FORMAT §4.4)

    void curvesFollowFritschCarlson()
    {
        const ToneCurve curve({{0, 0}, {0.5, 0.25}, {1, 1}});
        // Slopes 0.5 and 1.5; tangents 0.5, 1.0, 1.5; at x = 0.25 (t = 0.5, h = 0.5):
        // 0.5·0 + 0.125·0.5·0.5 + 0.5·0.25 − 0.125·0.5·1.0 = 0.09375.
        QVERIFY(std::abs(curve.value(0.25) - 0.09375) < 1e-12);
        QCOMPARE(curve.tangents(), (std::vector<double>{0.5, 1.0, 1.5}));
        QCOMPARE(curve.value(0.5), 0.25);
        // Flat outside the end points.
        const ToneCurve ends({{0.2, 0.1}, {0.8, 0.9}});
        QCOMPARE(ends.value(0.05), 0.1);
        QCOMPARE(ends.value(0.95), 0.9);
        // Monotone: never past its neighbours.
        const ToneCurve steep({{0, 0}, {0.1, 0.9}, {0.2, 0.92}, {1, 1}});
        double previous = 0;
        for (const double v : steep.table(1024)) {
            QVERIFY(v >= previous - 1e-12);
            QVERIFY(v <= 1);
            previous = v;
        }
        // At most 16 points: the first 15 and the last.
        std::vector<CurvePoint> many;
        for (int i = 0; i <= 20; ++i)
            many.push_back({i / 20.0, i / 20.0});
        const ToneCurve limited(many);
        QCOMPARE(limited.points().size(), size_t(16));
        QCOMPARE(limited.points().back().x, 1.0);
        QCOMPARE(limited.points()[14].x, 0.7);
        QVERIFY(ToneCurve().isIdentity());
    }

    void channelCurvesApplyAfterRgb()
    {
        ToneCurves curves;
        curves[ToneCurves::Rgb] = ToneCurve({{0, 0.2}, {1, 1}});
        curves[ToneCurves::Red] = ToneCurve({{0, 0}, {1, 0.5}});
        const auto table = curves.table();
        // Input 0 → rgb 0.2 → red 0.1, green 0.2, blue 0.2.
        QVERIFY(std::abs(table[0] - 0.1f) < 1e-6f);
        QVERIFY(std::abs(table[1] - 0.2f) < 1e-6f);
        FloatImage image(1, 1);
        image.rgb = {0.0f, 0.0f, 0.0f};
        EditRenderer::applyCurves(image, curves);
        QVERIFY(std::abs(image.rgb[0] - 0.1f) < 1e-4f);
        QVERIFY(std::abs(image.rgb[2] - 0.2f) < 1e-4f);
    }

    // MARK: Colour mixer (EDIT-FORMAT §4.5)

    void mixerWeightsAndFormula()
    {
        auto w = ColorMixer::weights(15);
        QCOMPARE(w[0].first, int(ColorMixer::Red));
        QCOMPARE(w[0].second, 0.5);
        QCOMPARE(w[1].first, int(ColorMixer::Orange));
        w = ColorMixer::weights(337.5);
        QCOMPARE(w[0].first, int(ColorMixer::Magenta));
        QCOMPARE(w[1].first, int(ColorMixer::Red));
        QCOMPARE(w[1].second, 0.5);
        w = ColorMixer::weights(202.5);
        QCOMPARE(w[0].first, int(ColorMixer::Aqua));
        QCOMPARE(w[0].second, 0.5);

        ColorMixer mixer;
        mixer[ColorMixer::Red].hue = 1;
        // Pure red (hue 0) turns by 30°: orange.
        auto out = mixer.map(1, 0, 0);
        const auto hsl = ColorMixer::hsl(out[0], out[1], out[2]);
        QVERIFY(std::abs(hsl[0] - 30) < 1e-9);
        // Greys stay grey.
        QCOMPARE(mixer.map(0.4, 0.4, 0.4), (std::array<double, 3>{0.4, 0.4, 0.4}));
        mixer = ColorMixer();
        mixer[ColorMixer::Red].saturation = -1;
        out = mixer.map(0.8, 0.2, 0.2);
        QVERIFY(std::abs(out[0] - out[1]) < 1e-9 && std::abs(out[1] - out[2]) < 1e-9);
        // Luminance: l + L × 0.5 × s × room.
        mixer = ColorMixer();
        mixer[ColorMixer::Red].luminance = 1;
        const auto before = ColorMixer::hsl(0.8, 0.2, 0.2); // l 0.5, s 0.6
        out = mixer.map(0.8, 0.2, 0.2);
        const auto after = ColorMixer::hsl(out[0], out[1], out[2]);
        QVERIFY(std::abs(after[2] - (before[2] + 1 * 0.5 * before[1] * (1 - before[2]))) < 1e-9);
    }

    void mixerRendersThroughTheCube()
    {
        ColorMixer mixer;
        mixer[ColorMixer::Blue].saturation = -1;
        FloatImage image(1, 1);
        image.rgb = {0.2f, 0.3f, 0.9f};
        EditRenderer::applyColorMixer(image, mixer);
        const auto direct = mixer.map(0.2, 0.3, 0.9);
        // Trilinear interpolation of the 32³ table is close to the formula.
        QVERIFY(std::abs(image.rgb[0] - direct[0]) < 0.02);
        QVERIFY(std::abs(image.rgb[2] - direct[2]) < 0.02);
    }

    // MARK: Adjustments (formulas of EDIT-FORMAT §4.2 as documented in EditRenderer.h)

    void exposureIsLinearLight()
    {
        const auto p = EditRenderer::exposure({0.5f, 0.25f, 0.75f}, 1);
        QVERIFY(std::abs(p.r - linearToSrgbRef(srgbToLinearRef(0.5) * 2)) < 2e-4);
        QVERIFY(std::abs(p.g - linearToSrgbRef(srgbToLinearRef(0.25) * 2)) < 2e-4);
        FloatImage image(1, 1);
        image.rgb = {0.5f, 0.25f, 0.75f};
        Adjustments a;
        a.exposure = -1;
        EditRenderer::applyAdjustments(image, a, false);
        QVERIFY(std::abs(image.rgb[0] - linearToSrgbRef(srgbToLinearRef(0.5) / 2)) < 2e-4);
    }

    void colorControlsFormula()
    {
        // CIColorControls works on linear light (measured against the Apple app, golden renders).
        const EditRenderer::Pixel in{0.6f, 0.4f, 0.2f};
        const double r = srgbToLinearRef(0.6), g = srgbToLinearRef(0.4), b = srgbToLinearRef(0.2);
        const double luma = 0.2125 * r + 0.7154 * g + 0.0721 * b;
        const auto out = EditRenderer::colorControls(in, 1.2, 0.1, 0.5);
        const auto expected = [&](double v) { return linearToSrgbRef(((luma + (v - luma) * 0.5) - 0.5) * 1.2 + 0.5 + 0.1); };
        QVERIFY(std::abs(out.r - expected(r)) < 2e-4);
        QVERIFY(std::abs(out.b - expected(b)) < 2e-4);
        const auto same = EditRenderer::colorControls(in, 1, 0, 1);
        QVERIFY(std::abs(same.r - in.r) < 1e-6 && std::abs(same.g - in.g) < 1e-6);
    }

    void highlightsAndShadowsMoveTheirTones()
    {
        const EditRenderer::Pixel dark{0.15f, 0.15f, 0.15f}, bright{0.92f, 0.92f, 0.92f};
        QVERIFY(EditRenderer::highlightShadow(dark, 1, 0.8).r > dark.r + 0.05f);
        QVERIFY(EditRenderer::highlightShadow(dark, 1, -0.8).r < dark.r);
        // Shadows touch the highlights less, and highlights leave the shadows alone (fitted tables, golden renders).
        QVERIFY(EditRenderer::highlightShadow(bright, 1, 0.8).r - bright.r < EditRenderer::highlightShadow(dark, 1, 0.8).r - dark.r);
        QVERIFY(EditRenderer::highlightShadow(bright, 0, 0).r < bright.r - 0.05f);
        QVERIFY(std::abs(EditRenderer::highlightShadow(dark, 0, 0).r - dark.r) < 0.01f);
        // Unchanged values change nothing.
        QVERIFY(std::abs(EditRenderer::highlightShadow(dark, 1, 0).r - dark.r) < 1e-6f);
        // Monotone.
        float previous = -1;
        for (int i = 0; i <= 100; ++i) {
            const float v = float(i) / 100;
            const float out = EditRenderer::highlightShadow({v, v, v}, 0, -1).r;
            QVERIFY(out >= previous - 1e-5f);
            previous = out;
        }
    }

    void vibranceSparesSaturatedColours()
    {
        const EditRenderer::Pixel dull{0.4f, 0.45f, 0.5f}, vivid{0.1f, 0.1f, 0.9f};
        const auto spread = [](EditRenderer::Pixel p) { return std::max({p.r, p.g, p.b}) - std::min({p.r, p.g, p.b}); };
        const double dullGain = spread(EditRenderer::vibrance(dull, 1)) / spread(dull);
        const double vividGain = spread(EditRenderer::vibrance(vivid, 1)) / spread(vivid);
        QVERIFY(dullGain > vividGain);
        QVERIFY(dullGain > 1.5);
        QVERIFY(spread(EditRenderer::vibrance(dull, -1)) < spread(dull));
    }

    void warmthAndTintShiftTheWhite()
    {
        const auto identity = EditRenderer::whiteBalanceMatrix(6500, 0, 6500, 0);
        for (int i = 0; i < 9; ++i)
            QVERIFY(std::abs(identity[size_t(i)] - (i % 4 == 0 ? 1 : 0)) < 1e-9);
        const EditRenderer::Pixel grey{0.5f, 0.5f, 0.5f};
        const auto warm = EditRenderer::temperatureTint(grey, 6500, 0, 6500 - 2000, 0);
        QVERIFY(warm.r > grey.r + 0.02f && warm.b < grey.b - 0.02f);
        const auto cool = EditRenderer::temperatureTint(grey, 6500, 0, 6500 + 2000, 0);
        QVERIFY(cool.r < grey.r && cool.b > grey.b);
        // As CITemperatureAndTint: a positive target tint renders greener, a negative one magenta.
        const auto green = EditRenderer::temperatureTint(grey, 6500, 0, 6500, 50);
        QVERIFY(green.g > green.r && green.g > green.b);
        const auto magenta = EditRenderer::temperatureTint(grey, 6500, 0, 6500, -50);
        QVERIFY(magenta.g < magenta.r && magenta.g < magenta.b);
    }

    void filtersAndVignette()
    {
        const EditRenderer::Pixel colour{0.7f, 0.4f, 0.2f};
        for (const auto f : {Filter::Mono, Filter::Silvertone, Filter::Noir}) {
            const auto out = EditRenderer::filter(colour, f);
            QCOMPARE(out.r, out.g);
            QCOMPARE(out.g, out.b);
        }
        const auto vivid = EditRenderer::filter(colour, Filter::Vivid);
        QVERIFY(vivid.r - vivid.b > colour.r - colour.b);
        const auto faded = EditRenderer::filter({0.5f, 0.2f, 0.1f}, Filter::Dramatic);
        QVERIFY(faded.r - faded.b < 0.4f);
        QCOMPARE(EditRenderer::vignetteFactor(0, 1), 1.0);
        QCOMPARE(EditRenderer::vignetteFactor(2, 1), 0.0);
        QVERIFY(EditRenderer::vignetteFactor(1, 1) > 0.5 && EditRenderer::vignetteFactor(1, 1) < 0.62);
        QVERIFY(EditRenderer::vignetteFactor(0.5, 2) < EditRenderer::vignetteFactor(0.5, 1));
    }

    void colorNoiseReductionKeepsLuminosity()
    {
        // The radius is relative to the picture: 0.0025 × 800 = 2 px at full strength.
        FloatImage image(800, 800);
        for (int y = 0; y < 800; ++y)
            for (int x = 0; x < 800; ++x) {
                float *p = image.pixel(x, y);
                const bool odd = (x + y) % 2;
                p[0] = odd ? 0.6f : 0.4f;
                p[1] = 0.5f;
                p[2] = odd ? 0.4f : 0.6f;
            }
        // The luminosity (W3C weights) of linear light stays.
        const auto lum = [](const float *p) {
            return 0.3f * srgbToLinear(p[0]) + 0.59f * srgbToLinear(p[1]) + 0.11f * srgbToLinear(p[2]);
        };
        const float before = lum(image.pixel(10, 11));
        EditRenderer::applyNoiseReduction(image, 0, 1);
        QVERIFY(std::abs(lum(image.pixel(10, 11)) - before) < 2e-4f);
        // The colour blotches are gone: red and blue agree.
        QVERIFY(std::abs(image.pixel(10, 11)[0] - image.pixel(10, 11)[2]) < 0.05f);
    }

    // MARK: Order of operations (EDIT-FORMAT §4.1)

    void adjustmentsComeBeforeCurvesAndFilterAfterMixer()
    {
        EditRecipe recipe;
        recipe.edits.adjustments.exposure = 1;
        recipe.edits.curves[ToneCurves::Rgb] = ToneCurve({{0, 0}, {0.6, 0.1}, {1, 1}});
        const QImage input = solid(2, 2, QColor::fromRgbF(0.5f, 0.5f, 0.5f));
        const QImage output = EditRenderer::render(input, recipe);
        // exposure first: 0.5 → ~0.686, then the curve.
        const double exposed = linearToSrgbRef(srgbToLinearRef(128 / 255.0) * 2);
        const double expected = recipe.edits.curves[ToneCurves::Rgb].value(exposed);
        QVERIFY(std::abs(at(output, 0, 0).redF() - expected) < 0.01);
        // The other order would give something else entirely.
        const double wrong = linearToSrgbRef(srgbToLinearRef(recipe.edits.curves[ToneCurves::Rgb].value(128 / 255.0)) * 2);
        QVERIFY(std::abs(expected - wrong) > 0.05);

        // Mono after the colour mixer: the mixer's colour change shows in the grey.
        EditRecipe mixed;
        mixed.edits.colorMixer[ColorMixer::Red].luminance = -1;
        mixed.edits.filter = Filter::Mono;
        const QImage red = solid(2, 2, QColor::fromRgbF(0.8f, 0.2f, 0.2f));
        EditRecipe monoOnly;
        monoOnly.edits.filter = Filter::Mono;
        QVERIFY(at(EditRenderer::render(red, mixed), 0, 0).redF() < at(EditRenderer::render(red, monoOnly), 0, 0).redF() - 0.02);
    }

    void vignetteIsCentredBeforeTheCrop()
    {
        EditRecipe recipe;
        recipe.edits.adjustments.vignette = 2;
        recipe.edits.crop = CropRect{0, 0, 0.5, 0.5};
        const QImage output = EditRenderer::render(solid(100, 100, Qt::white), recipe);
        QCOMPARE(output.size(), QSize(50, 50));
        // The top-left corner of the original is a corner of the vignette; the crop's bottom right is its centre.
        QVERIFY(at(output, 0, 0).redF() < 0.5);
        QVERIFY(at(output, 49, 49).redF() > 0.95);
    }

    // MARK: Geometry (EDIT-FORMAT §4.8)

    void quarterTurnsMirrorAndCrop()
    {
        QImage input(2, 1, QImage::Format_RGBX8888);
        input.setPixelColor(0, 0, Qt::red);
        input.setPixelColor(1, 0, Qt::blue);
        EditRecipe recipe;
        recipe.edits.rotation = 1; // clockwise: the left pixel goes up
        QImage out = EditRenderer::render(input, recipe);
        QCOMPARE(out.size(), QSize(1, 2));
        QCOMPARE(at(out, 0, 0), QColor(Qt::red));
        QCOMPARE(at(out, 0, 1), QColor(Qt::blue));
        recipe.edits.rotation = 3;
        out = EditRenderer::render(input, recipe);
        QCOMPARE(at(out, 0, 0), QColor(Qt::blue));
        recipe.edits.rotation = 0;
        recipe.edits.flipped = true;
        out = EditRenderer::render(input, recipe);
        QCOMPARE(at(out, 0, 0), QColor(Qt::blue));
        // Mirror after the turn.
        recipe.edits.rotation = 1;
        QImage tall(1, 2, QImage::Format_RGBX8888);
        tall.setPixelColor(0, 0, Qt::red);
        tall.setPixelColor(0, 1, Qt::blue);
        out = EditRenderer::render(tall, recipe);
        QCOMPARE(out.size(), QSize(2, 1));
        // Turned clockwise: blue left, red right; mirrored: red left.
        QCOMPARE(at(out, 0, 0), QColor(Qt::red));

        EditRecipe crop;
        crop.edits.aspect = Aspect::Square;
        QCOMPARE(EditRenderer::render(solid(400, 300, Qt::gray), crop).size(), QSize(300, 300));
        QCOMPARE(editedSize(crop.edits, QSize(400, 300)), QSize(300, 300));
        crop.edits.aspect = Aspect::SixteenNine;
        QCOMPARE(editedSize(crop.edits, QSize(300, 400)), QSize(225, 400)); // 9:16 on a portrait picture
    }

    void straightenTurnsCounterclockwiseAndCutsTheInside()
    {
        EditRecipe recipe;
        recipe.edits.straighten = 10;
        const double a = 10 * M_PI / 180;
        const double s = 1 / (std::cos(a) + std::sin(a) * 400.0 / 300.0);
        const QSize expected(int(std::round(400 * s)), int(std::round(300 * s)));
        QCOMPARE(editedSize(recipe.edits, QSize(400, 300)), expected);
        // A picture split left (black) / right (white): turned counterclockwise, the top of the dividing line
        // moves left, so the top centre is white and the bottom centre black.
        QImage split(400, 300, QImage::Format_RGBX8888);
        split.fill(Qt::black);
        for (int y = 0; y < 300; ++y)
            for (int x = 200; x < 400; ++x)
                split.setPixelColor(x, y, Qt::white);
        const QImage out = EditRenderer::render(split, recipe);
        QCOMPARE(out.size(), expected);
        QVERIFY(at(out, out.width() / 2, 2).redF() > 0.9);
        QVERIFY(at(out, out.width() / 2, out.height() - 3).redF() < 0.1);
    }

    // MARK: Removed objects (EDIT-FORMAT §4.9) and masks (§4.6)

    void pushPullFillsFromTheSurroundings()
    {
        FloatImage image(64, 64);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                float *p = image.pixel(x, y);
                p[0] = 0.2f;
                p[1] = 0.4f;
                p[2] = 0.6f;
            }
        std::vector<uint8_t> holes(64 * 64, 0);
        for (int y = 20; y < 40; ++y)
            for (int x = 20; x < 40; ++x) {
                holes[size_t(y) * 64 + size_t(x)] = 255;
                image.pixel(x, y)[0] = 1;
            }
        const auto filled = EditRenderer::pushPullFill(image, holes);
        QVERIFY(std::abs(filled.pixel(30, 30)[0] - 0.2f) < 1e-4f);
        QVERIFY(std::abs(filled.pixel(30, 30)[2] - 0.6f) < 1e-4f);
    }

    void brushStrokeRemovesADot()
    {
        QImage input = solid(200, 150, QColor(90, 140, 200));
        for (int y = 70; y < 80; ++y)
            for (int x = 95; x < 105; ++x)
                input.setPixelColor(x, y, Qt::black);
        EditRecipe recipe;
        RetouchStroke stroke;
        stroke.radius = 0.06;
        stroke.points = {{0.5, 0.5}};
        recipe.retouch.push_back(stroke);
        QCOMPARE(recipe.requiredVersion(), 2);
        const QImage out = EditRenderer::render(input, recipe);
        const QColor centre = at(out, 100, 75);
        QVERIFY(std::abs(centre.red() - 90) <= 3);
        QVERIFY(std::abs(centre.blue() - 200) <= 3);
        // Far away nothing changes.
        QCOMPARE(at(out, 5, 5), QColor(90, 140, 200));

        RetouchStroke area;
        area.kind = RetouchStroke::Kind::Area;
        area.width = 4;
        area.height = 3;
        area.runs = {5, 2, 5}; // the middle two cells of the middle row
        area.grow = 0;
        QVERIFY(!area.cells().empty());
        EditRecipe areaRecipe;
        areaRecipe.retouch.push_back(area);
        const QImage areaOut = EditRenderer::render(input, areaRecipe);
        QVERIFY(std::abs(at(areaOut, 100, 75).red() - 90) <= 3);
    }

    void skyMaskFindsTheSkyAndMasksApply()
    {
        QImage photo(192, 128, QImage::Format_RGBX8888);
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 192; ++x)
                photo.setPixelColor(x, y, y < 60 ? QColor(100, 150, 230) : QColor((x * 37 + y * 91) % 200, 120 + (x * y) % 60, 40));
        const auto mask = EditRenderer::skyMask(FloatImage::fromImage(photo));
        QVERIFY(mask);
        QVERIFY(mask->values[size_t(10) * size_t(mask->width) + 50] > 0.9f);
        QVERIFY(mask->values[size_t(110) * size_t(mask->width) + 50] < 0.1f);
        // No sky in a picture without one.
        QVERIFY(!EditRenderer::skyMask(FloatImage::fromImage(solid(100, 100, QColor(40, 120, 30)))));

        EditRecipe recipe;
        MaskAdjustment sky;
        sky.target = MaskTarget::Sky;
        sky.adjustments.exposure = -1;
        recipe.edits.masks.push_back(sky);
        MaskAdjustment people;
        people.target = MaskTarget::People;
        people.adjustments.exposure = 2;
        recipe.edits.masks.push_back(people);
        const QImage out = EditRenderer::render(photo, recipe);
        QVERIFY(at(out, 50, 10).blue() < 200);
        // People cannot be found here: that mask changes nothing (SPEC §7.15).
        QCOMPARE(at(out, 50, 110), at(photo, 50, 110));
        QVERIFY(!DefaultMaskProvider().canFind(MaskTarget::People));
    }

    // MARK: Storage (EDIT-FORMAT §2)

    void storeKeepsPendingChanges()
    {
        QTemporaryDir dir;
        ncp::store::AccountStore store(dir.filePath(u"library.sqlite"_s));
        store.migrate();
        QCOMPARE(store.db().userVersion(), ncp::store::AccountStore::schemaVersion);
        RecipeStore recipes(store.db());
        recipes.putLocal(7, "{}", 100);
        auto row = recipes.get(7);
        QVERIFY(row);
        QCOMPARE(row->pending, int(StoredRecipe::Upload));
        QVERIFY(row->etag.isEmpty());
        QCOMPARE(recipes.pending().size(), size_t(1));
        // Never on the server: a revert just forgets it.
        recipes.revertLocal(7, 101);
        QVERIFY(!recipes.get(7));
        recipes.storeServer(8, "{\"a\":1}", u"etag1"_s, 50, false);
        row = recipes.get(8);
        QCOMPARE(row->pending, int(StoredRecipe::Synced));
        QCOMPARE(row->etag, u"etag1"_s);
        // On the server: the revert waits for a DELETE with If-Match.
        recipes.revertLocal(8, 60);
        row = recipes.get(8);
        QCOMPARE(row->pending, int(StoredRecipe::Delete));
        QVERIFY(row->json.isEmpty());
        QCOMPARE(row->etag, u"etag1"_s);
        // A local edit keeps the ETag it is based on (for If-Match).
        recipes.putLocal(8, "{\"b\":2}", 70);
        row = recipes.get(8);
        QCOMPARE(row->pending, int(StoredRecipe::Upload));
        QCOMPARE(row->etag, u"etag1"_s);
        QCOMPARE(RecipeSync::recipePath(8), u"/.nextcloud-photos/edits/8.json"_s);
    }

    void laterEditWins()
    {
        QCOMPARE(resolveConflict(200, 100), ConflictWinner::Local);
        QCOMPARE(resolveConflict(100, 200), ConflictWinner::Server);
        QCOMPARE(resolveConflict(100, 100), ConflictWinner::Server);
    }

    // MARK: Edits written into files (EDIT-FORMAT §6)

    void exifIsKeptAndTurnedUpright()
    {
        // A JPEG with an APP1 Exif segment: big-endian TIFF, IFD0 with the orientation (6) and a link to IFD1.
        QByteArray tiff = QByteArray::fromHex("4d4d002a00000008" "0001" "011200030000000100060000" "0000001a");
        QByteArray payload = QByteArray("Exif\0\0", 6) + tiff;
        QByteArray app1 = QByteArray::fromHex("ffe1");
        app1.append(char((payload.size() + 2) >> 8));
        app1.append(char((payload.size() + 2) & 0xff));
        app1 += payload;
        QByteArray encoded;
        {
            QBuffer buffer(&encoded);
            buffer.open(QIODevice::WriteOnly);
            solid(8, 8, Qt::red).save(&buffer, "JPEG");
        }
        const QByteArray original = encoded.left(2) + app1 + encoded.mid(2);
        const QByteArray segment = files::exifSegment(original);
        QCOMPARE(segment.size(), app1.size());
        // Orientation 1, the thumbnail link gone.
        QCOMPARE(segment.mid(4 + 6 + 8 + 2 + 8, 2), QByteArray::fromHex("0001"));
        QCOMPARE(segment.right(4), QByteArray::fromHex("00000000"));
        const QByteArray written = files::encode(solid(16, 16, Qt::blue), u"jpg"_s, original);
        QVERIFY(written.contains(segment));
        QVERIFY(!QImage::fromData(written).isNull());
        QVERIFY(files::canRewrite(u"a.JPG"_s));
        QVERIFY(!files::canRewrite(u"a.heic"_s));
    }

    void colourProfileSurvivesApplyingTheEdit()
    {
        // A Display P3 photo (as phones take them): the rendered file must say P3 again, or every colour shifts.
        QImage photo = solid(32, 24, QColor(200, 60, 40));
        photo.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        QByteArray original;
        {
            QBuffer buffer(&original);
            buffer.open(QIODevice::WriteOnly);
            QVERIFY(photo.save(&buffer, "JPEG"));
        }
        const QImage decoded = QImage::fromData(original);
        QCOMPARE(decoded.colorSpace().primaries(), QColorSpace::Primaries::DciP3D65);
        EditRecipe recipe;
        recipe.edits.adjustments.exposure = 0.3;
        recipe.edits.rotation = 1;
        const QImage rendered = EditRenderer::render(decoded, recipe);
        QCOMPARE(rendered.size(), QSize(24, 32));
        QCOMPARE(rendered.colorSpace().primaries(), QColorSpace::Primaries::DciP3D65);
        for (const auto *format : {u"jpg", u"png"}) {
            const QByteArray written = files::encode(rendered, QString::fromUtf16(format), original);
            const QImage again = QImage::fromData(written);
            QVERIFY(!again.isNull());
            QVERIFY2(again.colorSpace().isValid(), "no colour profile in the written file");
            QCOMPARE(again.colorSpace().primaries(), QColorSpace::Primaries::DciP3D65);
            QVERIFY(again.colorSpace() != QColorSpace(QColorSpace::SRgb));
        }
        // A picture without a profile stays without one (taken as sRGB everywhere).
        QVERIFY(!EditRenderer::render(solid(4, 4, Qt::red), recipe).colorSpace().isValid());
        // A profile the reader did not take: the original's profile segments are copied.
        QImage unprofiled = rendered;
        unprofiled.setColorSpace(QColorSpace());
        const QImage copied = QImage::fromData(files::encode(unprofiled, u"jpg"_s, original));
        QCOMPARE(copied.colorSpace().primaries(), QColorSpace::Primaries::DciP3D65);
    }

    void renderKeepsIdentityPictures()
    {
        const QImage input = solid(31, 17, QColor(12, 200, 99));
        const QImage out = EditRenderer::render(input, EditRecipe());
        QCOMPARE(out.size(), input.size());
        QCOMPARE(at(out, 3, 3), QColor(12, 200, 99));
    }
};

QTEST_GUILESS_MAIN(TestEdit)
#include "test_edit.moc"
