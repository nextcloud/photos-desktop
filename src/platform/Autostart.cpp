// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace ncp::platform::Autostart {

namespace {
/// A profile (NCP_PROFILE, development) gets an entry of its own, so test instances never replace the real one.
QString profile()
{
    return qEnvironmentVariable("NCP_PROFILE");
}

QString suffix()
{
    return profile().isEmpty() ? QString() : u'-' + profile();
}

#if defined(Q_OS_WIN)
const QString runKey = u"HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"_s;
QString valueName()
{
    return u"NextcloudPhotos"_s + suffix();
}
#elif defined(Q_OS_MACOS)
QString label()
{
    return u"com.nextcloud.photos.desktop"_s + suffix();
}
QString plistPath()
{
    return QDir::homePath() + u"/Library/LaunchAgents/"_s + label() + u".plist"_s;
}
QString xmlEscape(QString text)
{
    return text.replace(u'&', u"&amp;"_s).replace(u'<', u"&lt;"_s).replace(u'>', u"&gt;"_s);
}
#else
QString desktopFilePath()
{
    const QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return config + u"/autostart/com.nextcloud.photos"_s + suffix() + u".desktop"_s;
}
#endif
} // namespace

QString command()
{
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
#if defined(Q_OS_WIN)
    return u'"' + exe + u"\" --minimized"_s;
#else
    QString line = u'"' + exe + u"\" --minimized"_s;
    if (!profile().isEmpty())
        line = u"env NCP_PROFILE="_s + profile() + u' ' + line;
    return line;
#endif
}

QString location()
{
#if defined(Q_OS_WIN)
    return runKey + u'\\' + valueName();
#elif defined(Q_OS_MACOS)
    return plistPath();
#else
    return desktopFilePath();
#endif
}

bool isEnabled()
{
#if defined(Q_OS_WIN)
    QSettings run(runKey, QSettings::NativeFormat);
    return run.contains(valueName());
#elif defined(Q_OS_MACOS)
    return QFile::exists(plistPath());
#else
    return QFile::exists(desktopFilePath());
#endif
}

bool setEnabled(bool on)
{
#if defined(Q_OS_WIN)
    QSettings run(runKey, QSettings::NativeFormat);
    if (on)
        run.setValue(valueName(), command());
    else
        run.remove(valueName());
    run.sync();
    return run.status() == QSettings::NoError;
#elif defined(Q_OS_MACOS)
    if (!on)
        return !QFile::exists(plistPath()) || QFile::remove(plistPath());
    QDir().mkpath(QFileInfo(plistPath()).absolutePath());
    QSaveFile file(plistPath());
    if (!file.open(QIODevice::WriteOnly))
        return false;
    QString environment;
    if (!profile().isEmpty())
        environment = u"  <key>EnvironmentVariables</key>\n  <dict><key>NCP_PROFILE</key><string>"_s + xmlEscape(profile()) +
                      u"</string></dict>\n"_s;
    const QString plist = u"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                          u"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                          u"<plist version=\"1.0\">\n<dict>\n"
                          u"  <key>Label</key><string>"_s +
                          xmlEscape(label()) +
                          u"</string>\n"
                          u"  <key>ProgramArguments</key>\n  <array><string>"_s +
                          xmlEscape(QCoreApplication::applicationFilePath()) +
                          u"</string><string>--minimized</string></array>\n"
                          u"  <key>RunAtLoad</key><true/>\n"_s +
                          environment + u"</dict>\n</plist>\n"_s;
    file.write(plist.toUtf8());
    return file.commit();
#else
    if (!on)
        return !QFile::exists(desktopFilePath()) || QFile::remove(desktopFilePath());
    QDir().mkpath(QFileInfo(desktopFilePath()).absolutePath());
    QSaveFile file(desktopFilePath());
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QString entry = u"[Desktop Entry]\n"
                          u"Type=Application\n"
                          u"Name=Nextcloud Photos\n"
                          u"Comment="_s +
                          QCoreApplication::translate("Autostart", "Backs up your photos in the background") +
                          u"\n"
                          u"Exec="_s +
                          command() +
                          u"\n"
                          u"Icon=com.nextcloud.photos\n"
                          u"Terminal=false\n"
                          u"X-GNOME-Autostart-enabled=true\n"
                          u"X-KDE-autostart-after=panel\n"_s;
    file.write(entry.toUtf8());
    return file.commit();
#endif
}

} // namespace ncp::platform::Autostart
