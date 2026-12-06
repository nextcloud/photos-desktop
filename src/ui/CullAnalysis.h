// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The culling view's analysis of the photo shown (SPEC-2026-11-27 §7.1 row §16.5; Apple §16.5.2): sharpness and
// exposure hints, focus peaking (F), clipping warnings (J) and the histogram (H), computed on the CPU from the 1024 px
// preview
// (`domain::CullLoupe`; overlays are therefore coarser than the photo at 100 %), and the exposure line from Insights'
// EXIF. `CullOverlayItem` and `CullHistogramItem` draw them.

#pragma once

#include "core/Session.h"
#include "domain/CullLoupe.h"
#include "SessionBound.h"

#include <QImage>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickPaintedItem>

namespace ncp::ui {

class CullAnalysis : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(qint64 fileId READ fileId WRITE setFileId NOTIFY fileIdChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    /// "Sharp", "Looks soft"… and "Highlights clipped (4 %)"…
    Q_PROPERTY(QString focusText READ focusText NOTIFY changed)
    Q_PROPERTY(QString exposureText READ exposureText NOTIFY changed)
    /// "Sharp" | "fair" | "soft" | "" (for the colour of the hint).
    Q_PROPERTY(QString focus READ focus NOTIFY changed)
    Q_PROPERTY(bool exposureWarning READ exposureWarning NOTIFY changed)
    Q_PROPERTY(double sharpness READ sharpness NOTIFY changed)
    Q_PROPERTY(double peakingCoverage READ peakingCoverage NOTIFY changed)
    Q_PROPERTY(double clippingCoverage READ clippingCoverage NOTIFY changed)
    /// "35 mm ƒ/2.8 1/250 s ISO 400" (empty while unknown).
    Q_PROPERTY(QString exposureLine READ exposureLine NOTIFY exposureLineChanged)

public:
    explicit CullAnalysis(QObject *parent = nullptr);
    qint64 fileId() const { return m_fileId; }
    void setFileId(qint64 fileId);
    bool ready() const { return m_ready; }
    QString focusText() const;
    QString exposureText() const;
    QString focus() const;
    bool exposureWarning() const;
    double sharpness() const { return m_hints.sharpness; }
    double peakingCoverage() const { return m_peakingCoverage; }
    double clippingCoverage() const { return m_clippingCoverage; }
    QString exposureLine() const { return m_exposureLine; }

    QImage overlay(const QString &mode) const { return mode == u"clipping" ? m_clipping : m_peaking; }
    const domain::CullHistogram &histogram() const { return m_histogram; }

Q_SIGNALS:
    void sessionChanged();
    void fileIdChanged();
    void changed();
    void exposureLineChanged();

private:
    void start();
    void compute(const QImage &image);
    void updateExposureLine();

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
    qint64 m_fileId = 0;
    QString m_cacheKey;
    quint64 m_generation = 0;
    bool m_ready = false;
    domain::CullHints m_hints;
    domain::CullHistogram m_histogram;
    QImage m_peaking, m_clipping;
    double m_peakingCoverage = 0, m_clippingCoverage = 0;
    QString m_exposureLine;
    QMetaObject::Connection m_loaded, m_facts;
};

/// Focus peaking or clipping warnings over the photo (stretch to the photo's rectangle).
class CullOverlayItem : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::ui::CullAnalysis *analysis READ analysis WRITE setAnalysis NOTIFY analysisChanged)
    /// "peaking" or "clipping".
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)

public:
    explicit CullOverlayItem(QQuickItem *parent = nullptr);
    CullAnalysis *analysis() const { return m_analysis; }
    void setAnalysis(CullAnalysis *analysis);
    QString mode() const { return m_mode; }
    void setMode(const QString &mode);
    void paint(QPainter *painter) override;

Q_SIGNALS:
    void analysisChanged();
    void modeChanged();

private:
    QPointer<CullAnalysis> m_analysis;
    QString m_mode = QStringLiteral("peaking");
};

/// Luminance and RGB histogram with clipping triangles.
class CullHistogramItem : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::ui::CullAnalysis *analysis READ analysis WRITE setAnalysis NOTIFY analysisChanged)

public:
    explicit CullHistogramItem(QQuickItem *parent = nullptr);
    CullAnalysis *analysis() const { return m_analysis; }
    void setAnalysis(CullAnalysis *analysis);
    void paint(QPainter *painter) override;

Q_SIGNALS:
    void analysisChanged();

private:
    QPointer<CullAnalysis> m_analysis;
};

} // namespace ncp::ui
