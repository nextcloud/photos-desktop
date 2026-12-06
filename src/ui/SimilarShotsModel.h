// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Clean up's "Similar shots" (Apple §19.3): series of one scene with the best shot to keep.

#pragma once

#include "core/CullService.h"
#include "core/InsightsService.h"
#include "core/Session.h"
#include "core/SimilarService.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariant>

namespace ncp::ui {

/// Clean up's "Similar shots" (Apple §19.3): series of one scene with the best shot to keep.
class SimilarShotsModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    /// [{id, shots, best, kept: [ids], others: [ids], bytes, reason, items: [{fileId, shot, name, size, canDelete,
    /// preview}]}], newest first.
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    Q_PROPERTY(double bytes READ bytes NOTIFY changed)
    Q_PROPERTY(int analysed READ analysed NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)

public:
    explicit SimilarShotsModel(QObject *parent = nullptr);
    ~SimilarShotsModel() override;
    bool loading() const { return m_loading; }
    QVariantList groups() const { return m_groups; }
    double bytes() const { return m_bytes; }
    int analysed() const { return m_service ? m_service->analysed() : 0; }
    int total() const { return m_service ? m_service->total() : 0; }
    Q_INVOKABLE void reload();
    /// Series listed at most (the bytes count all).
    static constexpr int maxGroups = 200;

Q_SIGNALS:
    void sessionChanged();
    void changed();
    void progressChanged();

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QPointer<core::SimilarService> m_service;
    bool m_loading = false;
    QVariantList m_groups;
    double m_bytes = 0;
    int m_lastAnalysed = -1;
};

} // namespace ncp::ui
