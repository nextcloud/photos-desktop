// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The small pictures the photo grid draws over its tiles (SPEC §6.4): the favourite heart, the selection check, the
// Live Photo and offline marks, ratings and flags ("cull:…"), the backup states ("backup-…") and a video's duration
// ("duration:…"). Hand-drawn paths, so they are sharp at every scale and need no icon files; PhotoGrid caches them as
// textures.

#pragma once

#include <QColor>
#include <QImage>
#include <QString>

namespace ncp::ui::PhotoGridBadges {

/// The badge called `name` (as PhotoGrid names them, e.g. "heart"; text badges carry their text in the name) for a
/// screen with device pixel ratio `dpr`, in the app's accent colour where a badge uses it. A null image for an unknown
/// name.
QImage draw(const QString &name, double dpr, const QColor &accent);

} // namespace ncp::ui::PhotoGridBadges
