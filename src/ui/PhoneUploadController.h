// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Add from Phone…" (SPEC-2026-11-27 §8.9, the desktop counterpart of Continuity Camera): the dialog's view model. The
// link, the polling for arrivals and their way into the index and the album are `core::PhoneUploadService`; this shows
// its state, the link as a QR code and when it expires, and stops the service when the dialog closes (or the app
// quits).

#pragma once

#include "core/PhoneUploadService.h"
#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

class PhoneUploadController : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// The album the arrivals go into (empty: the Library only).
    Q_PROPERTY(QString albumId READ albumId WRITE setAlbumId NOTIFY albumIdChanged)
    /// "idle", "creating", "ready", "failed".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString url READ url NOTIFY stateChanged)
    Q_PROPERTY(QString token READ token NOTIFY stateChanged)
    Q_PROPERTY(QString folder READ folder NOTIFY stateChanged)
    /// The QR code as a `data:image/png` URL.
    Q_PROPERTY(QString qrSource READ qrSource NOTIFY stateChanged)
    Q_PROPERTY(QString expiresText READ expiresText NOTIFY stateChanged)
    Q_PROPERTY(int arrivals READ arrivals NOTIFY arrivalsChanged)
    Q_PROPERTY(QString lastArrival READ lastArrival NOTIFY arrivalsChanged)
    /// The server allows public links (else the command is hidden).
    Q_PROPERTY(bool available READ available NOTIFY sessionChanged)

public:
    explicit PhoneUploadController(QObject *parent = nullptr);
    ~PhoneUploadController() override;

    QString albumId() const { return m_albumId; }
    void setAlbumId(const QString &albumId);
    QString state() const { return m_state; }
    QString error() const { return m_error; }
    QString url() const { return m_url; }
    QString token() const { return m_token; }
    QString folder() const { return m_folder; }
    QString qrSource() const { return m_qrSource; }
    QString expiresText() const { return m_expiresText; }
    int arrivals() const { return m_arrivals; }
    QString lastArrival() const { return m_lastArrival; }
    bool available() const;

    /// Creates the folder and the link.
    Q_INVOKABLE void start();
    /// Deletes the link (the folder and what arrived stay).
    Q_INVOKABLE void stop();
    /// The link's id on the server (automation and tests).
    Q_INVOKABLE QString shareId() const { return m_shareId; }

    /// A QR code of `text` as a PNG data URL (black on white, quiet zone of 4 modules).
    static QString qrDataUrl(const QString &text, int scale = 8);

Q_SIGNALS:
    void sessionChanged();
    void albumIdChanged();
    void stateChanged();
    void arrivalsChanged();

private:
    void setState(const QString &state, const QString &error = {});
    void clearLink();

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    /// The link and its arrivals (core); made for the session.
    core::PhoneUploadService *m_service = nullptr;
    QString m_albumId;
    QString m_state = QStringLiteral("idle");
    QString m_error;
    QString m_shareId;
    QString m_url;
    QString m_token;
    QString m_folder;
    QString m_qrSource;
    QString m_expiresText;
    QString m_lastArrival;
    int m_arrivals = 0;
};

} // namespace ncp::ui
