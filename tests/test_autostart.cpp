// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Start at login (SPEC §4.4): the command the entry starts — the image itself for an AppImage (not its temporary
// mount), desktop-entry quoting on Linux, and the command line the Background portal gets inside Flatpak.

#include "platform/Autostart.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace ncp::platform;

class TestAutostart : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void portalCommandLine()
    {
        QCOMPARE(Autostart::portalCommandLine({}), (QStringList{u"nextcloud-photos"_s, u"--minimized"_s}));
        QCOMPARE(Autostart::portalCommandLine(u"dev"_s),
                 (QStringList{u"env"_s, u"NCP_PROFILE=dev"_s, u"nextcloud-photos"_s, u"--minimized"_s}));
    }

    void execLine()
    {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        QCOMPARE(Autostart::execLine(u"/usr/bin/nextcloud-photos"_s, {}), u"/usr/bin/nextcloud-photos --minimized"_s);
        QCOMPARE(Autostart::execLine(u"/home/me/My Apps/Nextcloud_Photos.AppImage"_s, {}),
                 u"\"/home/me/My Apps/Nextcloud_Photos.AppImage\" --minimized"_s);
        // `$` escaped inside the quotes, then the backslash itself escaped for the desktop file; `%` doubled.
        QCOMPARE(Autostart::execLine(u"/home/a$b/100%.AppImage"_s, {}),
                 u"\"/home/a\\\\$b/100%%.AppImage\" --minimized"_s);
        QCOMPARE(Autostart::execLine(u"/usr/bin/nextcloud-photos"_s, u"dev"_s),
                 u"env NCP_PROFILE=dev /usr/bin/nextcloud-photos --minimized"_s);
#else
        QCOMPARE(Autostart::execLine(u"C:\\Apps\\nextcloud-photos.exe"_s, {}),
                 u"\"C:\\Apps\\nextcloud-photos.exe\" --minimized"_s);
#endif
    }

    void commandPerPackage()
    {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        qunsetenv("NCP_PROFILE");
        qunsetenv("FLATPAK_ID");
        // An AppImage: the image, which stays where the user put it (the executable is in a temporary mount).
        qputenv("APPIMAGE", "/home/me/Apps/Nextcloud_Photos-0.2.0-x86_64.AppImage");
        QCOMPARE(Autostart::command(), u"/home/me/Apps/Nextcloud_Photos-0.2.0-x86_64.AppImage --minimized"_s);
        QVERIFY(Autostart::location().endsWith(u"/autostart/com.nextcloud.photos.desktop"_s));
        qunsetenv("APPIMAGE");
        QVERIFY(Autostart::command().startsWith(QCoreApplication::applicationFilePath()));
        // Flatpak: the Background portal makes the entry from the sandbox's command line.
        qputenv("FLATPAK_ID", "com.nextcloud.photos");
        QCOMPARE(Autostart::command(), u"nextcloud-photos --minimized"_s);
        QCOMPARE(Autostart::location(), u"org.freedesktop.portal.Background"_s);
        qunsetenv("FLATPAK_ID");
#else
        QVERIFY(Autostart::command().endsWith(u"--minimized"_s));
#endif
    }
};

QTEST_GUILESS_MAIN(TestAutostart)
#include "test_autostart.moc"
