// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// File-manager integration that the user installs from Settings › File manager (SPEC-2026-11-27 §8.4) when the package
// could not install it (AppImage, a build from source): the GNOME Files (Nautilus) script and the KDE Dolphin service
// menu, both calling `nextcloud-photos --upload FILES…`. The files themselves are in `shell/linux/` (also installed by
// `cmake --install` on Linux). Not inside Flatpak: the sandbox has its own ~/.local/share, so the files would never
// reach the file manager (`available` is false and installing fails there).
//
// Windows (win-shell): the packages install it, so `available` is false there. The MSI installs "Send to › Nextcloud
// Photos" (`nextcloud-photos.exe --upload --`) and the classic verb "Upload to Nextcloud Photos" for images, videos and
// folders (packaging/windows/NextcloudPhotos.wxs); the MSIX declares the `IExplorerCommand` of `shell/windows`
// (`desktop4:FileExplorerContextMenus`) and a share target (platform/ShellShareTarget).

#pragma once

#include <QObject>
#include <QString>

namespace ncp::core {

class ShellIntegration : public QObject
{
    Q_OBJECT
    /// Whether this platform has something to install here (Linux, outside Flatpak).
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
    /// Inside a Flatpak sandbox (`FLATPAK_ID` is set): files written to the data folder stay in the sandbox.
    static bool sandboxed();
    /// The file's text with `nextcloud-photos` replaced by `command` in its Exec lines (and in the script's exec).
    static QString withCommand(const QString &text, const QString &command);

Q_SIGNALS:
    void changed();

private:
    QString m_dataDirectory;
    QString m_command;
};

} // namespace ncp::core
