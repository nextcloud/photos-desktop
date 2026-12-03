// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ShellIntegration.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

static void initShellResources()
{
    // The resources live in this static library; make sure they are registered.
    Q_INIT_RESOURCE(ncp_shell);
}

namespace ncp::core {

ShellIntegration::ShellIntegration(QObject *parent)
    : ShellIntegration(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation), launcherCommand(), parent)
{
}

ShellIntegration::ShellIntegration(QString dataDirectory, QString command, QObject *parent)
    : QObject(parent)
    , m_dataDirectory(std::move(dataDirectory))
    , m_command(std::move(command))
{
    initShellResources();
}

bool ShellIntegration::available() const
{
#ifdef Q_OS_LINUX
    return !sandboxed();
#else
    return false;
#endif
}

QString ShellIntegration::path(Kind kind) const
{
    switch (kind) {
    case Kind::Nautilus:
        return m_dataDirectory + u"/nautilus/scripts/Upload to Nextcloud Photos"_s;
    case Kind::Dolphin:
        return m_dataDirectory + u"/kio/servicemenus/com.nextcloud.photos.desktop"_s;
    }
    return {};
}

bool ShellIntegration::nautilusInstalled() const
{
    return QFileInfo::exists(path(Kind::Nautilus));
}

bool ShellIntegration::dolphinInstalled() const
{
    return QFileInfo::exists(path(Kind::Dolphin));
}

bool ShellIntegration::sandboxed()
{
    return !qEnvironmentVariableIsEmpty("FLATPAK_ID");
}

QString ShellIntegration::launcherCommand()
{
    if (sandboxed())
        return u"flatpak run "_s + qEnvironmentVariable("FLATPAK_ID");
    QString executable = qEnvironmentVariable("APPIMAGE");
    if (executable.isEmpty())
        executable = QCoreApplication::applicationFilePath();
    if (executable.isEmpty())
        return u"nextcloud-photos"_s;
    // Exec keys and sh both take a double-quoted path.
    if (executable.contains(u' '))
        return u'"' + executable + u'"';
    return executable;
}

QString ShellIntegration::withCommand(const QString &text, const QString &command)
{
    QString result = text;
    static const QRegularExpression execLine(uR"(^(Exec=|exec )nextcloud-photos(?=\s|$))"_s, QRegularExpression::MultilineOption);
    result.replace(execLine, u"\\1"_s + command);
    return result;
}

bool ShellIntegration::install(Kind kind)
{
    // The sandbox's data folder is not the one the file manager reads: never report an install that cannot work.
    if (sandboxed())
        return false;
    const QString source = kind == Kind::Nautilus ? u":/shell/nautilus/Upload to Nextcloud Photos"_s
                                                  : u":/shell/dolphin/com.nextcloud.photos.desktop"_s;
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly))
        return false;
    const QString text = withCommand(QString::fromUtf8(input.readAll()), m_command);
    const QString target = path(kind);
    if (!QDir().mkpath(QFileInfo(target).absolutePath()))
        return false;
    QSaveFile output(target);
    if (!output.open(QIODevice::WriteOnly))
        return false;
    output.write(text.toUtf8());
    if (!output.commit())
        return false;
    // Nautilus runs only executable scripts; Dolphin (KF 5.85+) shows service menus outside system folders only when
    // they are executable.
    QFile::setPermissions(target, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                      QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                      QFileDevice::ExeOther);
    Q_EMIT changed();
    return true;
}

bool ShellIntegration::remove(Kind kind)
{
    const bool removed = QFile::remove(path(kind));
    Q_EMIT changed();
    return removed;
}

} // namespace ncp::core
