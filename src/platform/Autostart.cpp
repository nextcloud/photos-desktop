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
#include <QUuid>

#ifdef NCP_HAVE_LINUX_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QLoggingCategory>
#endif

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

/// Inside Flatpak the host's autostart folder is out of reach: the Background portal makes the entry.
bool flatpak()
{
    return !qEnvironmentVariableIsEmpty("FLATPAK_ID");
}

/// The portal's entry cannot be read from inside the sandbox; what was last asked for is kept here.
QString portalKey()
{
    return u"autostart/backgroundPortal"_s;
}

/// Desktop-entry Exec quoting: `%` doubled (field codes), arguments with reserved characters in double quotes with `"`,
/// `` ` ``, `$` and `\` escaped inside them; then backslashes once more, since the Exec value is itself an escaped
/// string.
QString quoteExecArgument(QString argument)
{
    argument.replace(u"%"_s, u"%%"_s);
    static const QString reserved = u" \t\n\"'\\><~|&;$*?#()`"_s;
    bool needsQuotes = argument.isEmpty();
    for (const QChar c : argument)
        needsQuotes = needsQuotes || reserved.contains(c);
    if (!needsQuotes)
        return argument;
    QString quoted;
    for (const QChar c : argument) {
        if (c == u'"' || c == u'`' || c == u'$' || c == u'\\')
            quoted += u'\\';
        quoted += c;
    }
    quoted = u'"' + quoted + u'"';
    return quoted.replace(u"\\"_s, u"\\\\"_s);
}

#ifdef NCP_HAVE_LINUX_DBUS
Q_LOGGING_CATEGORY(lcAutostart, "ncp.autostart")

bool requestBackground(bool on)
{
    QDBusMessage message = QDBusMessage::createMethodCall(u"org.freedesktop.portal.Desktop"_s, u"/org/freedesktop/portal/desktop"_s,
                                                          u"org.freedesktop.portal.Background"_s, u"RequestBackground"_s);
    const QVariantMap options{
        {u"handle_token"_s, u"ncp_autostart_"_s + QUuid::createUuid().toString(QUuid::Id128)},
        {u"reason"_s, QCoreApplication::translate("Autostart", "Backs up your photos in the background")},
        {u"autostart"_s, on},
        {u"commandline"_s, portalCommandLine(profile())},
        {u"dbus-activatable"_s, false},
    };
    message << QString() << options;
    const QDBusMessage reply = QDBusConnection::sessionBus().call(message, QDBus::Block, 10000);
    if (reply.type() != QDBusMessage::ReplyMessage) {
        qCWarning(lcAutostart) << "Background portal:" << reply.errorName() << reply.errorMessage();
        return false;
    }
    return true;
}
#else
bool requestBackground(bool)
{
    return false;
}
#endif
#endif
} // namespace

QString execLine(const QString &program, const QString &profile)
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    QString line = quoteExecArgument(program) + u" --minimized"_s;
    if (!profile.isEmpty())
        line = u"env "_s + quoteExecArgument(u"NCP_PROFILE="_s + profile) + u' ' + line;
    return line;
#else
    QString line = u'"' + program + u"\" --minimized"_s;
    if (!profile.isEmpty())
        line = u"env NCP_PROFILE="_s + profile + u' ' + line;
    return line;
#endif
}

QStringList portalCommandLine(const QString &profile)
{
    // Inside the sandbox: the app's own command; the portal wraps it into `flatpak run`.
    QStringList line{u"nextcloud-photos"_s, u"--minimized"_s};
    if (!profile.isEmpty())
        line = QStringList{u"env"_s, u"NCP_PROFILE="_s + profile} + line;
    return line;
}

QString command()
{
    const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
#if defined(Q_OS_WIN)
    return u'"' + exe + u"\" --minimized"_s;
#elif defined(Q_OS_MACOS)
    return execLine(exe, profile());
#else
    if (flatpak())
        return portalCommandLine(profile()).join(u' ');
    // An AppImage runs from a temporary mount that is gone after logout: start the image itself.
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    return execLine(appImage.isEmpty() ? exe : appImage, profile());
#endif
}

QString location()
{
#if defined(Q_OS_WIN)
    return runKey + u'\\' + valueName();
#elif defined(Q_OS_MACOS)
    return plistPath();
#else
    if (flatpak())
        return u"org.freedesktop.portal.Background"_s;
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
    if (flatpak())
        return QSettings().value(portalKey(), false).toBool();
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
    if (flatpak()) {
        if (!requestBackground(on))
            return false;
        QSettings settings;
        settings.setValue(portalKey(), on);
        return true;
    }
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
