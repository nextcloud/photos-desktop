// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// `image://photos/<fileId>/<bucket>?etag=…&mime=…&path=…` for QML images (covers, viewer), served by the session's
// image pipeline. `image://local/<path>?max=N` decodes local files (HEIC, RAW) for the local viewer.

#pragma once

#include <QPointer>
#include <QQuickAsyncImageProvider>
#include <QQuickImageProvider>

namespace ncp::core {
class AppModel;
}

namespace ncp::ui {

class PreviewProvider : public QQuickAsyncImageProvider
{
public:
    explicit PreviewProvider(core::AppModel *app);
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    QPointer<core::AppModel> m_app;
};

/// `image://glyph/<hex codepoint>`: a glyph of the system's icon font (Segoe Fluent Icons on Windows 11), so native
/// controls can show Windows' own icons and tint them like any other icon.
class GlyphProvider : public QQuickImageProvider
{
public:
    GlyphProvider();
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};

class LocalImageProvider : public QQuickAsyncImageProvider
{
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};

} // namespace ncp::ui
