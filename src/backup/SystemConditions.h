// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// When the backup pauses by itself (SPEC §7.17.2): metered network (QNetworkInformation), no network, on battery
// (optional; Windows GetSystemPowerStatus, Linux /sys/class/power_supply, macOS IOKit power sources).
// Ported in spirit from photos-apple: PhotosBackup/SystemConditionsMonitor.swift.

#pragma once

#include <QObject>
#include <QTimer>

namespace ncp::backup {

class SystemConditions : public QObject
{
    Q_OBJECT
public:
    explicit SystemConditions(QObject *parent = nullptr);

    bool isMetered() const { return m_metered; }
    bool isOnline() const { return m_online; }
    bool isOnBattery() const { return m_onBattery; }

    /// Whether this computer runs on battery now (false when unknown or without a battery).
    static bool readOnBattery();

Q_SIGNALS:
    void changed();

private:
    void update();
    QTimer m_powerTimer;
    bool m_metered = false;
    bool m_online = true;
    bool m_onBattery = false;
};

} // namespace ncp::backup
