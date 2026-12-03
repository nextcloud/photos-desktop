// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QImage>
#include <QQuickImageResponse>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>

namespace ncp::ui {

/// An image response that work on other threads can finish safely. QML deletes a response once it is finished or
/// cancelled (a card scrolled away, a page left), possibly before a queued lookup or a download for it ends. Work that
/// outlives the request therefore holds the response's Handle, never the response itself: `deliver` finishes the
/// response only while it still exists.
class GuardedImageResponse final : public QQuickImageResponse
{
public:
    struct Handle {
        std::mutex mutex;
        GuardedImageResponse *response = nullptr;
    };

    GuardedImageResponse()
        : m_handle(std::make_shared<Handle>())
    {
        m_handle->response = this;
    }
    ~GuardedImageResponse() override
    {
        const std::lock_guard lock(m_handle->mutex);
        m_handle->response = nullptr;
    }

    std::shared_ptr<Handle> handle() const { return m_handle; }

    /// Finishes the response behind the handle, if it still exists. Safe from any thread.
    static void deliver(const std::shared_ptr<Handle> &handle, const QImage &image, const QString &error = {})
    {
        const std::lock_guard lock(handle->mutex);
        if (handle->response)
            handle->response->finish(image, error);
    }

    QQuickTextureFactory *textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_image); }
    QString errorString() const override { return m_error; }
    void cancel() override
    {
        if (!m_done.exchange(true))
            Q_EMIT finished();
    }

private:
    void finish(const QImage &image, const QString &error)
    {
        if (m_done.exchange(true))
            return;
        m_image = image;
        m_error = error;
        Q_EMIT finished();
    }

    std::shared_ptr<Handle> m_handle;
    QImage m_image;
    QString m_error;
    std::atomic<bool> m_done = false;
};

} // namespace ncp::ui
