// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Loads the previews of some photos as QImages through the account's image pipeline (memory → disk → server), for
// what the app draws itself: collages, postcards, sticker cut-outs, "Then and now" comparisons and exports. Edited
// photos come edited (their rendition tag is in the key). Calls back on the GUI thread once every image is there or
// failed (or after a time-out), with what it got.

#pragma once

#include "core/Session.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <functional>

namespace ncp::ui {

class CollageImageLoader : public QObject
{
    Q_OBJECT
public:
    using Done = std::function<void(const QHash<qint64, QImage> &images)>;

    /// Starts loading `fileIds` at `bucket` px; `done` is called once (also when the session goes away). The loader
    /// deletes itself afterwards.
    static void load(core::Session *session, const QList<qint64> &fileIds, int bucket, Done done, int timeoutMs = 45'000);

private:
    CollageImageLoader(core::Session *session, int bucket, Done done);
    void start(const QList<qint64> &fileIds, int timeoutMs);
    void onLoaded(const QString &cacheKey);
    void onFailed(const QString &cacheKey);
    void finish();

    QPointer<core::Session> m_session;
    int m_bucket;
    Done m_done;
    QHash<QString, qint64> m_pending; // cache key → file id
    QHash<QString, media::ImageKey> m_keys;
    QHash<qint64, QImage> m_images;
    QTimer m_timeout;
    bool m_finished = false;
};

} // namespace ncp::ui
