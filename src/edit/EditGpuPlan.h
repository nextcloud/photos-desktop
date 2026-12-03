// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the GPU renderer of edit recipes needs for one frame (SPEC §7.15): the uniform block and the table atlas of
// shaders/editgpu.frag, made from a recipe, and the source picture with the spatial steps done on the CPU (removed
// objects, noise reduction, auto-enhance, sharpness). The live editor shows it through EditGpuNode; export,
// thumbnails and "Apply edits to the file" keep the CPU reference renderer.
//
// Same formulas as EditRenderer: the tables are the CPU's own (ToneCurves::table, ColorMixer::cube, EditFittedData).
// Two simplifications, both only while editing: sharpness is applied to the source (before the colour steps instead
// of after the filter), and the partly covered edge pixels of a straightened picture are drawn whole.

#pragma once

#include "EditRecipe.h"
#include "EditRenderer.h"

#include <QImage>
#include <QTransform>

#include <array>
#include <memory>

namespace ncp::edit {

class EditGpuPlan
{
public:
    static constexpr int maximumMasks = 4;
    static constexpr int atlasWidth = 1024;
    static constexpr int atlasRows = 96 + 34 * maximumMasks;
    /// Floats of the uniform block after qt_Matrix, qt_Opacity and its padding (std140; see editgpu.frag).
    static constexpr int uniformFloats = 4 * 12 + 4 * 6 * maximumMasks;
    /// Offset of those floats and size of the whole block in bytes.
    static constexpr int uniformOffset = 80;
    static constexpr int uniformBytes = uniformOffset + 4 * uniformFloats;

    /// The GPU can show this recipe (at most four masks).
    static bool supports(const EditRecipe &recipe);
    /// The recipe's spatial steps on the CPU (RAW approximation, noise reduction, auto-enhance, sharpness), on a
    /// picture whose removed objects are filled already: the GPU's source picture.
    static FloatImage sourceStage(const FloatImage &picture, const EditRecipe &recipe);
    /// The parts of the recipe the source stage depends on: when they are equal, the source stays.
    static bool sameSourceStage(const EditRecipe &a, const EditRecipe &b);
    /// A float picture as a half-float texture image (alpha 1 unless it has one).
    static QImage textureImage(const FloatImage &image);

    /// Builds the frame for a source of `sourceSize` (the picture before geometry). `masks` finds the masks on
    /// `maskSource` (the picture before any edit, at any size).
    EditGpuPlan(const EditRecipe &recipe, QSize sourceSize, bool crops, const FloatImage &maskSource = {},
                MaskProvider *masks = nullptr);

    /// Size of the edited picture (after geometry) for a source of the plan's size.
    QSize outputSize() const { return m_outputSize; }
    const std::array<float, uniformFloats> &uniforms() const { return m_uniforms; }
    /// RGBA32F, atlasWidth × atlasRows.
    const QImage &atlas() const { return m_atlas; }
    /// RGBA8: masks 0…3 in the channels (1×1 black without masks).
    const QImage &maskImage() const { return m_maskImage; }
    /// Output uv (0…1) → source uv (0…1).
    QTransform geometry() const { return m_geometry; }

private:
    std::array<float, uniformFloats> m_uniforms{};
    QImage m_atlas;
    QImage m_maskImage;
    QTransform m_geometry;
    QSize m_outputSize;
};

} // namespace ncp::edit
