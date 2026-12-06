// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Utilities › Insights (Apple §16.5.1).

#pragma once

#include "core/CullService.h"
#include "core/InsightsService.h"
#include "core/Session.h"
#include "core/SimilarService.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

/// Utilities › Insights (Apple §16.5.1).
class InsightsModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool reading READ reading NOTIFY progressChanged)
    Q_PROPERTY(int read READ read NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY summaryChanged)
    Q_PROPERTY(int analysed READ analysed NOTIFY summaryChanged)
    Q_PROPERTY(int withCameraData READ withCameraData NOTIFY summaryChanged)
    Q_PROPERTY(int reviewed READ reviewed NOTIFY summaryChanged)
    Q_PROPERTY(int keepers READ keepers NOTIFY summaryChanged)
    /// Each a list of bars: [{label, filter, count}].
    Q_PROPERTY(QVariantList cameras READ cameras NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList lenses READ lenses NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList focalLengths READ focalLengths NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList apertures READ apertures NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList isos READ isos NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList shutterSpeeds READ shutterSpeeds NOTIFY summaryChanged)
    Q_PROPERTY(QVariantList hours READ hours NOTIFY summaryChanged)
    /// [{label, filter, count (keepers), total, rate}].
    Q_PROPERTY(QVariantList keeperRates READ keeperRates NOTIFY summaryChanged)

public:
    explicit InsightsModel(QObject *parent = nullptr);
    bool reading() const { return m_service && m_service->reading(); }
    int read() const { return m_service ? m_service->read() : 0; }
    int total() const { return m_service ? m_service->total() : 0; }
    bool loaded() const { return m_loaded; }
    int analysed() const { return m_summary.analysed; }
    int withCameraData() const { return m_summary.withCameraData; }
    int reviewed() const { return m_summary.reviewed; }
    int keepers() const { return m_summary.keepers; }
    QVariantList cameras() const { return m_cameras; }
    QVariantList lenses() const { return m_lenses; }
    QVariantList focalLengths() const { return m_focal; }
    QVariantList apertures() const { return m_apertures; }
    QVariantList isos() const { return m_isos; }
    QVariantList shutterSpeeds() const { return m_shutter; }
    QVariantList hours() const { return m_hours; }
    QVariantList keeperRates() const { return m_rates; }

    Q_INVOKABLE void reload();
    /// Asks for the photos of a bar (answers with `photosReady`).
    Q_INVOKABLE void openPhotos(const QString &filter, const QString &title);

Q_SIGNALS:
    void sessionChanged();
    void progressChanged();
    void summaryChanged();
    /// `key` is a `MediaModel` key (source "ids").
    void photosReady(const QString &title, const QString &key, int count);

private:
    void apply(const domain::InsightsSummary &summary);
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAboutToChange() override;
    void sessionAssigned() override;
    void sessionBound() override;
    QPointer<core::InsightsService> m_service;
    domain::InsightsSummary m_summary;
    bool m_loaded = false;
    QVariantList m_cameras, m_lenses, m_focal, m_apertures, m_isos, m_shutter, m_hours, m_rates;
    QHash<QString, QString> m_titles;
    QTimer m_refresh;
};

} // namespace ncp::ui
