// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The photo of the day for QML (SPEC-2026-11-27 §7.1 row §15.8.4; Apple §15.8.4): chosen once a day off the GUI thread
// from the index, remembered for 60 days so it does not repeat, shown on a card in Memories and usable as the wallpaper
// (§8.8).

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>

namespace ncp::ui {

class PhotoOfDayModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(qint64 fileId READ fileId NOTIFY changed)
    Q_PROPERTY(QString etag READ etag NOTIFY changed)
    Q_PROPERTY(QString caption READ caption NOTIFY changed)
    Q_PROPERTY(QString dateText READ dateText NOTIFY changed)
    /// `image://photos/…` of the photo at 1024 px.
    Q_PROPERTY(QString source READ source NOTIFY changed)

public:
    explicit PhotoOfDayModel(QObject *parent = nullptr);
    bool available() const { return m_fileId > 0; }
    qint64 fileId() const { return m_fileId; }
    QString etag() const { return m_etag; }
    QString caption() const { return m_caption; }
    QString dateText() const { return m_dateText; }
    QString source() const;

    Q_INVOKABLE void reload();

Q_SIGNALS:
    void sessionChanged();
    void changed();

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    qint64 m_fileId = 0;
    QString m_etag;
    QString m_mimeType;
    QString m_caption;
    QString m_dateText;
    QDate m_day;
    quint64 m_generation = 0;
    QTimer m_dayTimer;
    QTimer m_debounce;
};

} // namespace ncp::ui
