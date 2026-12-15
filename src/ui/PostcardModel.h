// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Send as postcard…" (Apple §16.7.1, Apple §16.7.1): a photo, a style, a message, a recipient's name, the lettering
// and the stamp's design, drawn as the two sides of a card. Sending uploads `1 Front.jpg` and `2 Back.jpg` into
// `/Postcards/<yyyy-MM-dd> <place>` (with `.nomedia` in `/Postcards`, so cards stay out of the timeline) and makes a
// read-only public link labelled "Postcard to <name>" whose note is the message. Then the card can go out by e-mail
// (Linux: the desktop portal with both pictures attached; elsewhere the mail app without attachments, the pictures
// shown in their folder), the link can be copied, or the pictures saved to a folder.

#pragma once

#include "core/Session.h"
#include "domain/PostcardRules.h"
#include "SessionBound.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

class PostcardModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(qint64 fileId READ fileId WRITE setFileId NOTIFY photoChanged)
    Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY contentChanged)
    Q_PROPERTY(QString message READ message WRITE setMessage NOTIFY contentChanged)
    Q_PROPERTY(QString recipient READ recipient WRITE setRecipient NOTIFY contentChanged)
    Q_PROPERTY(QString greeting READ greeting WRITE setGreeting NOTIFY contentChanged)
    Q_PROPERTY(QString stamp READ stamp WRITE setStamp NOTIFY contentChanged)
    Q_PROPERTY(QString place READ place NOTIFY photoChanged)
    Q_PROPERTY(QStringList stampDesigns READ stampDesigns CONSTANT)
    Q_PROPERTY(int maximumMessageLength READ maximumMessageLength CONSTANT)
    Q_PROPERTY(double aspect READ aspect NOTIFY photoChanged)
    Q_PROPERTY(QString frontSource READ frontSource NOTIFY previewChanged)
    Q_PROPERTY(QString backSource READ backSource NOTIFY previewChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY previewChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool sent READ sent NOTIFY stateChanged)
    Q_PROPERTY(QString link READ link NOTIFY stateChanged)
    Q_PROPERTY(QString folder READ folder NOTIFY stateChanged)
    /// Whether the mail app can get the pictures attached (Linux portal).
    Q_PROPERTY(bool canAttach READ canAttach NOTIFY canAttachChanged)

public:
    explicit PostcardModel(QObject *parent = nullptr);
    ~PostcardModel() override;

    qint64 fileId() const { return m_fileId; }
    void setFileId(qint64 fileId);
    QString style() const { return domain::postcardStyleName(m_content.style); }
    void setStyle(const QString &style);
    QString message() const { return m_content.message; }
    void setMessage(const QString &message);
    QString recipient() const { return m_content.recipient; }
    void setRecipient(const QString &recipient);
    QString greeting() const { return m_content.greeting; }
    void setGreeting(const QString &greeting);
    QString stamp() const { return m_content.stamp; }
    void setStamp(const QString &stamp);
    QString place() const { return m_content.place; }
    QStringList stampDesigns() const;
    int maximumMessageLength() const { return domain::PostcardContent::maximumMessageLength; }
    double aspect() const;
    QString frontSource() const { return m_frontSource; }
    QString backSource() const { return m_backSource; }
    bool loading() const { return m_loading; }
    bool busy() const { return m_busy; }
    bool sent() const { return m_sent; }
    QString link() const { return m_link; }
    QString folder() const { return m_folder; }
    bool canAttach() const;

    Q_INVOKABLE QString styleTitle(const QString &style) const;
    /// Uploads the card and makes its link (`sentChanged`, or `failed`).
    Q_INVOKABLE void send();
    /// Opens the mail app with the card (see the class comment).
    Q_INVOKABLE void email();
    /// Saves both sides as JPEGs into a local folder.
    Q_INVOKABLE void saveTo(const QUrl &folderUrl);
    /// Both sides at full size into local files `<path>-front.jpg` / `-back.jpg` (automation, tests).
    Q_INVOKABLE bool renderToFiles(const QString &basePath);

Q_SIGNALS:
    void sessionChanged();
    void canAttachChanged();
    void photoChanged();
    void contentChanged();
    void previewChanged();
    void stateChanged();
    void info(const QString &text);
    void failed(const QString &message);
    void savedTo(const QString &folder);

private:
    void loadPhoto();
    void schedulePreview();
    void renderPreview();
    /// Writes both sides at full size into `folder`; returns the two paths (empty on failure).
    QStringList writeSides(const QString &folder) const;
    QString subject() const;
    QString mailBody() const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
    qint64 m_fileId = 0;
    QImage m_photo;
    double m_photoAspect = 1.5;
    domain::PostcardContent m_content;
    bool m_greetingEdited = false;
    QString m_frontSource;
    QString m_backSource;
    bool m_loading = false;
    bool m_busy = false;
    bool m_sent = false;
    QString m_link;
    QString m_folder;
    QTimer m_previewTimer;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
