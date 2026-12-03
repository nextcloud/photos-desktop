// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ported from photos-apple: PhotosCore/AppLock.swift (the state part).

#include "AppLockPolicy.h"

#include <algorithm>

namespace ncp::domain {

AppLockState::AppLockState(Settings settings)
    : m_settings(settings)
    , m_locked(settings.enabled)
{
}

void AppLockState::setSettings(const Settings &settings)
{
    m_settings = settings;
    if (!m_settings.enabled) {
        m_locked = false;
        m_awaySince.reset();
    }
}

void AppLockState::didGoAway(double now, bool authenticating)
{
    if (!m_settings.enabled || authenticating)
        return;
    if (!m_awaySince)
        m_awaySince = now;
    if (m_settings.timeout <= 0)
        m_locked = true;
}

void AppLockState::refresh(double now)
{
    if (!m_settings.enabled || !m_awaySince || now - *m_awaySince < m_settings.timeout)
        return;
    m_locked = true;
}

void AppLockState::didComeBack(double now)
{
    refresh(now);
    m_awaySince.reset();
}

void AppLockState::screenLocked(bool lockOnScreenLock)
{
    if (m_settings.enabled && lockOnScreenLock)
        m_locked = true;
}

void AppLockState::lock()
{
    if (m_settings.enabled)
        m_locked = true;
}

void AppLockState::unlocked()
{
    m_locked = false;
    m_awaySince.reset();
}

bool isAppAway(bool appHidden, int visibleWindows, int minimisedWindows)
{
    return appHidden || visibleWindows <= 0 || minimisedWindows >= visibleWindows;
}

namespace AppLockPin {

bool isAcceptable(const QString &pin)
{
    if (pin.size() < 6)
        return false;
    return std::none_of(pin.begin(), pin.end(), [](QChar c) { return c.isSpace() && c != u' '; });
}

int lockoutSeconds(int failures)
{
    static constexpr int delays[] = {30, 60, 300, 900, 3600};
    if (failures < 5)
        return 0;
    return delays[std::min(failures - 5, int(std::size(delays)) - 1)];
}

} // namespace AppLockPin

} // namespace ncp::domain
