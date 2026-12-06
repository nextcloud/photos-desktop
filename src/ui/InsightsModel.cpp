// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "InsightsModel.h"

#include "CullModelsShared.h"

using namespace Qt::StringLiterals;

namespace ncp::ui {

using namespace CullModelsShared;

InsightsModel::InsightsModel(QObject *parent) : QObject(parent)
{
    // Numbers refresh at most every 3 s while the camera data is read (Apple §16.5.1).
    m_refresh.setSingleShot(true);
    m_refresh.setInterval(3000);
    connect(&m_refresh, &QTimer::timeout, this, &InsightsModel::reload);
}

void InsightsModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    if (m_service)
        disconnect(m_service, nullptr, this, nullptr);
    m_session = session;
    m_service = core::InsightsService::of(session);
    if (m_service) {
        connect(m_service, &core::InsightsService::progressChanged, this, [this] {
            Q_EMIT progressChanged();
            if (!m_refresh.isActive())
                m_refresh.start();
        });
        connect(m_service, &core::InsightsService::summaryReady, this, &InsightsModel::apply);
        connect(m_service, &core::InsightsService::photosReady, this,
                [this](const QString &filter, const QList<FileId> &ids) {
                    if (!m_titles.contains(filter))
                        return;
                    Q_EMIT photosReady(m_titles.take(filter), idKey(ids), int(ids.size()));
                });
        m_service->start();
    }
    Q_EMIT sessionChanged();
    Q_EMIT progressChanged();
    reload();
}

void InsightsModel::reload()
{
    if (m_service)
        m_service->summarize();
}

void InsightsModel::openPhotos(const QString &filter, const QString &title)
{
    if (!m_service)
        return;
    m_titles.insert(filter, title);
    m_service->photos(filter);
}

void InsightsModel::apply(const domain::InsightsSummary &summary)
{
    using domain::InsightsFilter;
    namespace PI = domain::PhotoInsights;
    m_summary = summary;
    m_loaded = true;
    auto named = [](const std::vector<domain::InsightsBar> &bars, InsightsFilter::Kind kind) {
        QVariantList list;
        for (const auto &bar : bars) {
            InsightsFilter f;
            f.kind = kind;
            f.name = bar.key;
            list << QVariantMap{{u"label"_s, bar.key}, {u"filter"_s, f.toString()}, {u"count"_s, bar.count}};
        }
        return list;
    };
    auto stops = [](const std::vector<domain::InsightsBar> &bars, InsightsFilter::Kind kind, QString (*text)(double)) {
        QVariantList list;
        for (const auto &bar : bars) {
            InsightsFilter f;
            f.kind = kind;
            f.stop = bar.stop;
            list << QVariantMap{{u"label"_s, text(bar.stop)}, {u"filter"_s, f.toString()}, {u"count"_s, bar.count}};
        }
        return list;
    };
    m_cameras = named(summary.cameras, InsightsFilter::Kind::Camera);
    m_lenses = named(summary.lenses, InsightsFilter::Kind::Lens);
    m_focal = stops(summary.focalLengths, InsightsFilter::Kind::FocalLength, &PI::focalText);
    m_apertures = stops(summary.apertures, InsightsFilter::Kind::Aperture, &PI::apertureText);
    m_isos = stops(summary.isos, InsightsFilter::Kind::Iso, &PI::isoText);
    m_shutter = stops(summary.shutterSpeeds, InsightsFilter::Kind::Shutter, &PI::shutterText);
    m_hours.clear();
    for (int hour = 0; hour < 24; ++hour) {
        InsightsFilter f;
        f.kind = InsightsFilter::Kind::Hour;
        f.hour = hour;
        m_hours << QVariantMap{{u"label"_s, QString::number(hour)},
                               {u"filter"_s, f.toString()},
                               {u"count"_s, summary.hours[size_t(hour)]}};
    }
    m_rates.clear();
    for (const auto &rate : summary.keeperRates) {
        InsightsFilter f;
        f.kind = InsightsFilter::Kind::Keepers;
        f.name = rate.lens;
        f.camera = rate.camera;
        m_rates << QVariantMap{{u"label"_s, rate.lens.isEmpty() ? rate.camera : rate.lens},
                               {u"filter"_s, f.toString()},
                               {u"count"_s, rate.keepers},
                               {u"total"_s, rate.total},
                               {u"rate"_s, rate.rate()}};
    }
    Q_EMIT summaryChanged();
}

} // namespace ncp::ui
