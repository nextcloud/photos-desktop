// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "PhoneUploadController.h"

#include "domain/PhoneUploadQr.h"

#include <QBuffer>
#include <QDateTime>
#include <QImage>
#include <QLocale>

using namespace Qt::StringLiterals;

namespace ncp::ui {

PhoneUploadController::PhoneUploadController(QObject *parent)
    : QObject(parent)
{
}

// The service (this object's child) deletes a link that is still there when it goes.
PhoneUploadController::~PhoneUploadController() = default;

void PhoneUploadController::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_state != u"idle")
        stop();
    delete m_service;
    m_service = nullptr;
    m_session = session;
    if (m_session) {
        m_service = new core::PhoneUploadService(m_session, this);
        m_service->setAlbumId(m_albumId);
        connect(m_service, &core::PhoneUploadService::ready, this, [this] {
            m_shareId = m_service->shareId();
            m_token = m_service->token();
            m_url = m_service->url();
            m_folder = m_service->folder();
            m_qrSource = qrDataUrl(m_url);
            m_expiresText =
                tr("The link works until %1.")
                    .arg(QLocale().toString(QTime::currentTime().addMSecs(core::PhoneUploadService::lifetimeMs),
                                            QLocale::ShortFormat));
            setState(u"ready"_s);
        });
        connect(m_service, &core::PhoneUploadService::failed, this, [this](const QString &error) {
            setState(u"failed"_s, error.isEmpty() ? tr("The link could not be created.") : error);
        });
        connect(m_service, &core::PhoneUploadService::expired, this, [this] {
            clearLink();
            setState(u"idle"_s);
            setState(u"failed"_s, tr("The link has expired. Start again to get a new one."));
        });
        connect(m_service, &core::PhoneUploadService::arrived, this, [this](int total, const QString &lastName) {
            m_arrivals = total;
            m_lastArrival = lastName;
            Q_EMIT arrivalsChanged();
        });
    }
    Q_EMIT sessionChanged();
}

void PhoneUploadController::setAlbumId(const QString &albumId)
{
    if (m_albumId == albumId)
        return;
    m_albumId = albumId;
    if (m_service)
        m_service->setAlbumId(albumId);
    Q_EMIT albumIdChanged();
}

bool PhoneUploadController::available() const
{
    return m_session && m_session->features().has(ServerFeature::PublicLinks) && !m_session->signedOut();
}

void PhoneUploadController::setState(const QString &state, const QString &error)
{
    m_state = state;
    m_error = error;
    Q_EMIT stateChanged();
}

QString PhoneUploadController::qrDataUrl(const QString &text, int scale)
{
    const auto code = domain::PhoneUploadQr::encodeText(text);
    if (code.isNull())
        return {};
    constexpr int border = 4;
    const int side = (code.size() + 2 * border) * scale;
    QImage image(side, side, QImage::Format_Grayscale8);
    image.fill(255);
    for (int y = 0; y < code.size(); ++y) {
        for (int x = 0; x < code.size(); ++x) {
            if (!code.module(x, y))
                continue;
            for (int dy = 0; dy < scale; ++dy) {
                uchar *line = image.scanLine((y + border) * scale + dy);
                std::fill(line + (x + border) * scale, line + (x + border + 1) * scale, uchar(0));
            }
        }
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return u"data:image/png;base64,"_s + QString::fromLatin1(png.toBase64());
}

void PhoneUploadController::start()
{
    if (!m_session || !m_service || m_state == u"creating" || m_state == u"ready")
        return;
    setState(u"creating"_s);
    m_arrivals = 0;
    m_lastArrival.clear();
    Q_EMIT arrivalsChanged();
    m_service->start(tr("Add from Phone"));
}

void PhoneUploadController::clearLink()
{
    m_shareId.clear();
    m_url.clear();
    m_token.clear();
    m_qrSource.clear();
}

void PhoneUploadController::stop()
{
    if (m_service)
        m_service->stop();
    clearLink();
    setState(u"idle"_s);
}

} // namespace ncp::ui
