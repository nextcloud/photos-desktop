// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "TransferLimits.h"

#include <QCoreApplication>
#include <QLocale>
#include <QNetworkInformation>
#include <QSettings>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace ncp::ui {

using net::Bandwidth::Mode;

TransferLimits *TransferLimits::instance()
{
    static auto *limits = new TransferLimits(qApp);
    return limits;
}

TransferLimits *TransferLimits::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(instance(), QJSEngine::CppOwnership);
    return instance();
}

TransferLimits::TransferLimits(QObject *parent)
    : QObject(parent)
{
    QSettings settings;
    settings.beginGroup(u"transferLimits"_s);
    m_uploadMode = net::Bandwidth::modeFromString(settings.value(u"uploadMode"_s).toString());
    m_downloadMode = net::Bandwidth::modeFromString(settings.value(u"downloadMode"_s).toString());
    m_uploadLimit = std::max(1, settings.value(u"uploadLimit"_s, m_uploadLimit).toInt());
    m_downloadLimit = std::max(1, settings.value(u"downloadLimit"_s, m_downloadLimit).toInt());
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered)) {
        auto *info = QNetworkInformation::instance();
        m_systemMetered = info->isMetered();
        connect(info, &QNetworkInformation::isMeteredChanged, this, [this](bool metered) {
            m_systemMetered = metered;
            apply();
        });
    }
    apply();
}

void TransferLimits::setUploadMode(const QString &mode)
{
    m_uploadMode = net::Bandwidth::modeFromString(mode);
    save();
}

void TransferLimits::setUploadLimit(int kbps)
{
    m_uploadLimit = std::clamp(kbps, 1, 1'000'000);
    save();
}

void TransferLimits::setDownloadMode(const QString &mode)
{
    m_downloadMode = net::Bandwidth::modeFromString(mode);
    save();
}

void TransferLimits::setDownloadLimit(int kbps)
{
    m_downloadLimit = std::clamp(kbps, 1, 1'000'000);
    save();
}

void TransferLimits::simulateMetered(int metered)
{
    m_simulated = metered;
    apply();
}

void TransferLimits::save()
{
    QSettings settings;
    settings.beginGroup(u"transferLimits"_s);
    settings.setValue(u"uploadMode"_s, uploadMode());
    settings.setValue(u"downloadMode"_s, downloadMode());
    settings.setValue(u"uploadLimit"_s, m_uploadLimit);
    settings.setValue(u"downloadLimit"_s, m_downloadLimit);
    apply();
}

void TransferLimits::apply()
{
    m_metered = m_simulated >= 0 ? m_simulated > 0 : m_systemMetered;
    net::Bandwidth::upload().setRate(net::Bandwidth::effectiveRate(m_uploadMode, m_uploadLimit, m_metered, true));
    net::Bandwidth::download().setRate(net::Bandwidth::effectiveRate(m_downloadMode, m_downloadLimit, m_metered, false));
    Q_EMIT changed();
}

QString TransferLimits::describe(Mode mode, int limit, bool upload) const
{
    const qint64 rate = net::Bandwidth::effectiveRate(mode, limit, m_metered, upload);
    if (rate <= 0)
        return mode == Mode::Automatic ? tr("no limit now (not on a metered connection)") : tr("no limit");
    const QString value = tr("%1 KB/s").arg(QLocale().toString(rate / 1000));
    return mode == Mode::Automatic ? tr("%1 (metered connection)").arg(value) : value;
}

QString TransferLimits::summary() const
{
    return tr("Uploads: %1 · Downloads: %2").arg(describe(m_uploadMode, m_uploadLimit, true), describe(m_downloadMode, m_downloadLimit, false));
}

} // namespace ncp::ui
