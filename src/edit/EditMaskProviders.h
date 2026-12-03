// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The masks this computer can find (SPEC §7.15, SPEC-2026-11-27 §9; EDIT-FORMAT §4.6). The sky heuristic works
// everywhere. Subject, background and people need the operating system's segmentation: on Windows the Windows AI APIs
// (Windows App SDK, `Microsoft.Windows.AI.Imaging.ImageObjectExtractor`, Copilot+ PCs) — wired here as a stub until the
// app links the Windows App SDK; elsewhere none, and those masks "change nothing" while the editor says why.

#pragma once

#include "EditRenderer.h"

namespace ncp::edit {

/// The provider renditions, the editor and exports use on this platform.
std::shared_ptr<MaskProvider> platformMaskProvider();

#ifdef Q_OS_WIN
class WindowsAiMaskProvider : public DefaultMaskProvider
{
public:
    std::optional<GrayImage> mask(MaskTarget target, const FloatImage &source) override;
    bool canFind(MaskTarget target) const override;
    /// The Windows AI image object extractor is there and ready (stub: always false until the Windows App SDK is
    /// linked; then `ImageObjectExtractor::GetReadyState()`).
    static bool available();
};
#endif

} // namespace ncp::edit
