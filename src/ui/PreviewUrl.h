// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The URLs of the `image://photos` provider (PreviewProvider), built in one place.

#pragma once

#include "model/Model.h"

#include <QString>

namespace ncp::ui {

/// Builds `image://photos/...` URLs (shared by models and the viewer).
QString previewUrl(FileId fileId, const QString &etag, int bucket, const QString &mimeType = {},
                   const QString &collectionPath = {}, bool hasPreview = true, const QString &edit = {});

} // namespace ncp::ui
