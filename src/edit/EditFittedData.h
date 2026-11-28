// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Response tables of Core Image filters that have no published formula, fitted to renders of the Apple app
// (tools/golden-renders/fit-tables.py writes EditFittedData.cpp). EditRenderer and the GPU shaders read them; the
// layouts are described at each table.

#pragma once

namespace ncp::edit::fitted {

/// CIVibrance: T(x, amount) over 17 amounts (−1…1) × 33 x (0…1), row-major by amount.
extern const float vibranceCurve[17 * 33];
/// CIVibrance's skin protection: a soft wedge in the chroma plane (see EditRenderer::vibrance).
extern const float vibranceSkin[12];
/// CIHighlightShadowAdjust: 9 highlight amounts (0, 0.125 … 1) and 17 shadow amounts (−1, −0.875 … 1), each a 17 × 17
/// table out = F(sqrt(max), c / max) in sRGB, row-major by sqrt(max).
extern const float highlightTables[9 * 17 * 17];
extern const float shadowTables[17 * 17 * 17];
/// CIPhotoEffect looks in the order of Filter (vivid … noir): 11³ RGB entries each, red fastest, sRGB in and out.
extern const float filterLuts[7 * 11 * 11 * 11 * 3];
/// CIVignette (radius 2): the linear-light factor at intensity 1 over rho 0…2 (33 points), rho = distance from the
/// centre over half the shorter side; factor^intensity for other intensities.
extern const float vignetteProfile[33];

inline constexpr int vibranceAmounts = 17;
inline constexpr int vibranceSamples = 33;
inline constexpr int toneSize = 17;
inline constexpr int lutSize = 11;
inline constexpr int vignetteSamples = 33;

} // namespace ncp::edit::fitted
