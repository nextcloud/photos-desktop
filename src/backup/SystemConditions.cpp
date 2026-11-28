// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SystemConditions.h"

#include <QDir>
#include <QFile>
#include <QNetworkInformation>

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#endif

using namespace Qt::StringLiterals;

namespace ncp::backup {

SystemConditions::SystemConditions(QObject *parent)
    : QObject(parent)
{
    if (QNetworkInformation::loadDefaultBackend()) {
        if (auto *info = QNetworkInformation::instance()) {
            connect(info, &QNetworkInformation::isMeteredChanged, this, &SystemConditions::update);
            connect(info, &QNetworkInformation::reachabilityChanged, this, &SystemConditions::update);
        }
    }
    // Power has no change signal in Qt: asked once a minute.
    m_powerTimer.setInterval(60'000);
    connect(&m_powerTimer, &QTimer::timeout, this, &SystemConditions::update);
    m_powerTimer.start();
    update();
}

void SystemConditions::update()
{
    bool metered = false;
    bool online = true;
    if (auto *info = QNetworkInformation::instance()) {
        if (info->supports(QNetworkInformation::Feature::Metered))
            metered = info->isMetered();
        if (info->supports(QNetworkInformation::Feature::Reachability))
            online = info->reachability() != QNetworkInformation::Reachability::Disconnected;
    }
    const bool battery = readOnBattery();
    if (metered == m_metered && online == m_online && battery == m_onBattery)
        return;
    m_metered = metered;
    m_online = online;
    m_onBattery = battery;
    Q_EMIT changed();
}

bool SystemConditions::readOnBattery()
{
#if defined(Q_OS_WIN)
    SYSTEM_POWER_STATUS status;
    if (!GetSystemPowerStatus(&status))
        return false;
    return status.ACLineStatus == 0;
#elif defined(Q_OS_MACOS)
    CFTypeRef info = IOPSCopyPowerSourcesInfo();
    if (!info)
        return false;
    CFStringRef type = IOPSGetProvidingPowerSourceType(info);
    const bool battery = type && CFStringCompare(type, CFSTR(kIOPSBatteryPowerValue), 0) == kCFCompareEqualTo;
    CFRelease(info);
    return battery;
#elif defined(Q_OS_LINUX)
    // On battery when a mains supply exists and none of them is online.
    const QDir supplies(u"/sys/class/power_supply"_s);
    bool sawMains = false;
    for (const QString &name : supplies.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile type(supplies.filePath(name + u"/type"_s));
        if (!type.open(QIODevice::ReadOnly) || type.readAll().trimmed() != "Mains")
            continue;
        sawMains = true;
        QFile online(supplies.filePath(name + u"/online"_s));
        if (online.open(QIODevice::ReadOnly) && online.readAll().trimmed() == "1")
            return false;
    }
    return sawMains;
#else
    return false;
#endif
}

} // namespace ncp::backup
