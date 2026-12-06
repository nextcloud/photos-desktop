// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Settings › Storage › Previews (SPEC §5.5, Apple §18.2.3): how much the previews on disk take, the limit in effect
// ("1.2 GB, up to 2 GB"), the choice of limit (Automatic: a twentieth of the free space, 512 MB – 4 GB; or 1–100 GB),
// and what is decoded in memory. Sizes are measured off the GUI thread.

#pragma once

#include "core/Session.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

class CacheSettingsModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(qint64 usageBytes READ usageBytes NOTIFY changed)
    Q_PROPERTY(qint64 limitBytes READ limitBytes NOTIFY changed)
    Q_PROPERTY(qint64 memoryBytes READ memoryBytes NOTIFY changed)
    /// The chosen limit in bytes; 0 is Automatic.
    Q_PROPERTY(qint64 setting READ setting NOTIFY changed)
    /// [{text, bytes}] for the limit's menu.
    Q_PROPERTY(QVariantList choices READ choices CONSTANT)
    Q_PROPERTY(bool measuring READ measuring NOTIFY changed)

public:
    explicit CacheSettingsModel(QObject *parent = nullptr);

    qint64 usageBytes() const { return m_usage; }
    qint64 limitBytes() const;
    qint64 memoryBytes() const;
    qint64 setting() const;
    QVariantList choices() const;
    bool measuring() const { return m_measuring; }

    /// 0: Automatic. Applies at once and trims when the cache is over the new limit.
    Q_INVOKABLE void setLimit(qint64 bytes);
    Q_INVOKABLE void refresh();

Q_SIGNALS:
    void sessionChanged();
    void changed();

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    qint64 m_usage = 0;
    bool m_measuring = false;
    int m_generation = 0;
};

} // namespace ncp::ui
