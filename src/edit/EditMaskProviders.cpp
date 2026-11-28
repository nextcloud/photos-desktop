// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditMaskProviders.h"

namespace ncp::edit {

std::shared_ptr<MaskProvider> platformMaskProvider()
{
#ifdef Q_OS_WIN
    static const auto provider = std::make_shared<WindowsAiMaskProvider>();
#else
    static const auto provider = std::make_shared<DefaultMaskProvider>();
#endif
    return provider;
}

#ifdef Q_OS_WIN
bool WindowsAiMaskProvider::available()
{
    // Stub (unverified on Windows): the Windows App SDK is not linked yet. With it, this asks
    // Microsoft::Windows::AI::Imaging::ImageObjectExtractor::GetReadyState() == AIFeatureReadyState::Ready.
    return false;
}

bool WindowsAiMaskProvider::canFind(MaskTarget target) const
{
    if (target == MaskTarget::Subject || target == MaskTarget::Background || target == MaskTarget::People)
        return available();
    return DefaultMaskProvider::canFind(target);
}

std::optional<GrayImage> WindowsAiMaskProvider::mask(MaskTarget target, const FloatImage &source)
{
    if (target == MaskTarget::Sky)
        return DefaultMaskProvider::mask(target, source);
    if (!available())
        return std::nullopt;
    // With the Windows App SDK: the picture at 768 px as a SoftwareBitmap, ImageObjectExtractor::CreateWithSoftwareBitmapAsync,
    // GetSoftwareBitmapObjectMask with a whole-picture hint for the subject (people: the extractor's person objects),
    // then EditRenderer::upsampleMask to the picture's size, as EDIT-FORMAT §4.6 asks.
    return std::nullopt;
}
#endif

} // namespace ncp::edit
