// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Tray.h"

#include "core/BackupModel.h"

#include <QApplication>
#include <QIcon>
#include <QMenu>
#include <QSystemTrayIcon>

using namespace Qt::StringLiterals;

namespace ncp::platform {

Tray::Tray(core::BackupModel *backup, std::function<void()> showWindow, QObject *parent)
    : QObject(parent)
    , m_backup(backup)
    , m_showWindow(std::move(showWindow))
{
    m_menu = new QMenu;
    m_menu->addAction(tr("Open Nextcloud Photos"), this, [this] { m_showWindow(); });
    m_menu->addSeparator();
    m_state = m_menu->addAction(QString());
    m_state->setEnabled(false);
    m_backUpNow = m_menu->addAction(tr("Back Up Now"), m_backup, &core::BackupModel::backUpNow);
    m_pauseHour = m_menu->addAction(tr("Pause for 1 Hour"), m_backup, [this] { m_backup->pauseFor(60); });
    m_pauseTomorrow = m_menu->addAction(tr("Pause Until Tomorrow"), m_backup, &core::BackupModel::pauseUntilTomorrow);
    m_resume = m_menu->addAction(tr("Resume"), m_backup, &core::BackupModel::resume);
    m_devicesSeparator = m_menu->addSeparator();
    // delight-a: the wallpaper shuffle (SPEC-2026-11-27 §8.8)
    m_nextWallpaper = m_menu->addAction(tr("Next Wallpaper"));
    m_nextWallpaper->setVisible(false);
    m_menu->addSeparator();
    m_menu->addAction(tr("Quit Nextcloud Photos"), this, [this] {
        if (m_quit)
            m_quit();
        else
            QCoreApplication::quit();
    });

    m_icon = new QSystemTrayIcon(QApplication::windowIcon(), this);
    m_icon->setContextMenu(m_menu);
    connect(m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            m_showWindow();
    });
    connect(m_icon, &QSystemTrayIcon::messageClicked, this, [this] {
        if (!m_lastDevice.isEmpty())
            m_backup->openImport(m_lastDevice);
        m_showWindow();
    });
    connect(m_backup, &core::BackupModel::statusChanged, this, &Tray::update);
    connect(m_backup, &core::BackupModel::settingsChanged, this, &Tray::update);
    connect(m_backup, &core::BackupModel::devicesChanged, this, &Tray::rebuildDevices);
    connect(m_backup, &core::BackupModel::deviceAppeared, this, [this](const QString &id, const QString &label) {
        m_lastDevice = id;
        notify(tr("%1 is connected").arg(label), tr("Import its photos and videos to your Nextcloud."));
    });
    rebuildDevices();
    update();
}

Tray::~Tray()
{
    delete m_menu;
}

bool Tray::isAvailable() const
{
    return QSystemTrayIcon::isSystemTrayAvailable();
}

bool Tray::isVisible() const
{
    return m_icon->isVisible();
}

bool Tray::notify(const QString &title, const QString &text)
{
    if (!m_icon->isVisible() || !QSystemTrayIcon::supportsMessages())
        return false;
    m_icon->showMessage(title, text, QApplication::windowIcon(), 8000);
    return true;
}

void Tray::update()
{
    const bool on = m_backup->enabled();
    const QString state = m_backup->stateText();
    QString tip = tr("Nextcloud Photos") + u'\n' + state;
    if (m_backup->running() && m_backup->progress() > 0)
        tip += u" (%1 %)"_s.arg(qRound(m_backup->progress() * 100));
    if (!m_backup->summaryText().isEmpty())
        tip += u'\n' + m_backup->summaryText();
    m_icon->setToolTip(tip);
    m_state->setText(state);
    m_state->setVisible(on);
    m_backUpNow->setVisible(on);
    m_backUpNow->setEnabled(on && !m_backup->running());
    const bool userPaused = m_backup->userPaused();
    m_pauseHour->setVisible(on && !userPaused);
    m_pauseTomorrow->setVisible(on && !userPaused);
    m_resume->setVisible(on && userPaused);
    // delight-a: Guest Mode leaves Open and Quit only.
    m_nextWallpaper->setVisible(m_wallpaperShuffle && !m_restricted);
    if (m_restricted) {
        for (QAction *action : {m_state, m_backUpNow, m_pauseHour, m_pauseTomorrow, m_resume})
            action->setVisible(false);
    }
    for (QAction *action : std::as_const(m_deviceActions))
        action->setVisible(!m_restricted);
    // The tray is there while the app works in the background: backup on, the wallpaper shuffle, or a device can be
    // imported.
    const bool wanted = isAvailable() && (m_backup->keepRunningInBackground() || m_wallpaperShuffle || !m_deviceActions.isEmpty());
    if (m_icon->isVisible() != wanted)
        m_icon->setVisible(wanted);
}

void Tray::rebuildDevices()
{
    for (QAction *action : std::as_const(m_deviceActions)) {
        m_menu->removeAction(action);
        action->deleteLater();
    }
    m_deviceActions.clear();
    QAction *before = nullptr;
    const auto actions = m_menu->actions();
    const qsizetype at = actions.indexOf(m_devicesSeparator);
    if (at >= 0 && at + 1 < actions.size())
        before = actions.at(at + 1);
    for (const QVariant &value : m_backup->devices()) {
        const QVariantMap device = value.toMap();
        const QString id = device.value(u"id"_s).toString();
        auto *action = new QAction(tr("Import from %1…").arg(device.value(u"label"_s).toString()), m_menu);
        connect(action, &QAction::triggered, this, [this, id] {
            m_backup->openImport(id);
            m_showWindow();
        });
        m_menu->insertAction(before, action);
        m_deviceActions.append(action);
    }
    update();
}

void Tray::setWallpaperShuffle(bool on, std::function<void()> next)
{
    m_wallpaperShuffle = on;
    m_nextWallpaper->disconnect(this);
    if (next)
        connect(m_nextWallpaper, &QAction::triggered, this, [next] { next(); });
    update();
}

void Tray::setRestricted(bool restricted)
{
    m_restricted = restricted;
    update();
}

QStringList Tray::menuEntries() const
{
    QStringList entries;
    for (const QAction *action : m_menu->actions()) {
        if (action->isSeparator()) {
            entries.append(u"—"_s);
            continue;
        }
        if (!action->isVisible())
            continue;
        entries.append(action->text() + (action->isEnabled() ? QString() : u" (disabled)"_s));
    }
    return entries;
}

} // namespace ncp::platform
