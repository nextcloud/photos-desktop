// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// memory-perf: Settings › Storage › Smart offline for QML (SPEC §7.19, Apple §15.8.1): the space to use (Off / Small
// 1 GB / Medium 5 GB / Large 20 GB, per computer), Keep originals, what is kept and what that covers, and why nothing is
// downloaded now (a metered network, power saving).

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>

namespace ncp::ui {

class SmartOfflineModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY changed)
    /// "off", "small", "medium", "large".
    Q_PROPERTY(QString budget READ budget WRITE setBudget NOTIFY changed)
    Q_PROPERTY(bool keepOriginals READ keepOriginals WRITE setKeepOriginals NOTIFY changed)
    Q_PROPERTY(QString usageText READ usageText NOTIFY changed)
    Q_PROPERTY(QString coverageText READ coverageText NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)

public:
    explicit SmartOfflineModel(QObject *parent = nullptr);

    QString budget() const;
    void setBudget(const QString &budget);
    bool keepOriginals() const;
    void setKeepOriginals(bool keep);
    QString usageText() const;
    QString coverageText() const;
    QString statusText() const;

    Q_INVOKABLE void updateNow();
    Q_INVOKABLE void removeAll();
    /// The manager's state as JSON (automation).
    Q_INVOKABLE QString stateJson() const;

Q_SIGNALS:
    void changed();

private:
    QVariantMap state() const;
    void emitSessionChanged() override { Q_EMIT changed(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    QMetaObject::Connection m_connection;
};

} // namespace ncp::ui
