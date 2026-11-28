// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// File-manager integration that the user installs from Settings › File manager (SPEC §8.4) when the package could not
// install it (Flatpak, AppImage, a build from source): the GNOME Files (Nautilus) script and the KDE Dolphin service
// menu, both calling `nextcloud-photos --upload FILES…`. The files themselves are in `shell/linux/` (also installed
// by `cmake --install` on Linux).
//
// Windows (not built here; plan): the MSI installs a "Send to" shortcut (`%APPDATA%\Microsoft\Windows\SendTo\
// Nextcloud Photos.lnk`, target `nextcloud-photos.exe --upload`) and the `IExplorerCommand` handler DLL of `shell/
// windows` (SPEC §8.4); the MSIX declares the same with `desktop4:FileExplorerContextMenus` and a share target. Creating
// the .lnk from the app would need IShellLinkW (COM), so the app does not offer it; `available` is false there.

#pragma once

#include <QObject>
#include <QString>

namespace ncp::core {

class ShellIntegration : public QObject
{
    Q_OBJECT
    /// Whether this platform has something to install here (Linux).
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool nautilusInstalled READ nautilusInstalled NOTIFY changed)
    Q_PROPERTY(bool dolphinInstalled READ dolphinInstalled NOTIFY changed)
    Q_PROPERTY(QString nautilusPath READ nautilusPath CONSTANT)
    Q_PROPERTY(QString dolphinPath READ dolphinPath CONSTANT)

public:
    enum class Kind { Nautilus, Dolphin };

    explicit ShellIntegration(QObject *parent = nullptr);
    /// Installs below `dataDirectory` instead of the user's `~/.local/share` (tests).
    ShellIntegration(QString dataDirectory, QString command, QObject *parent = nullptr);

    bool available() const;
    bool nautilusInstalled() const;
    bool dolphinInstalled() const;
    QString nautilusPath() const { return path(Kind::Nautilus); }
    QString dolphinPath() const { return path(Kind::Dolphin); }

    Q_INVOKABLE bool installNautilusScript() { return install(Kind::Nautilus); }
    Q_INVOKABLE bool removeNautilusScript() { return remove(Kind::Nautilus); }
    Q_INVOKABLE bool installDolphinServiceMenu() { return install(Kind::Dolphin); }
    Q_INVOKABLE bool removeDolphinServiceMenu() { return remove(Kind::Dolphin); }

    bool install(Kind kind);
    bool remove(Kind kind);
    QString path(Kind kind) const;

    /// The command that starts this app: `flatpak run com.nextcloud.photos` in a Flatpak, the AppImage, else the
    /// running executable.
    static QString launcherCommand();
    /// The file's text with `nextcloud-photos` replaced by `command` in its Exec lines (and in the script's exec).
    static QString withCommand(const QString &text, const QString &command);

Q_SIGNALS:
    void changed();

private:
    QString m_dataDirectory;
    QString m_command;
};

} // namespace ncp::core
