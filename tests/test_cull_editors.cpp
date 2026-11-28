// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// photographer: "Edit in…" — desktop entries of the editors, their command lines, the names of saved copies.

#include "core/CullEditors.h"

#include <QTest>

using namespace ncp::core;
using namespace Qt::StringLiterals;

class TestCullEditors : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void execIsSplitLikeTheSpecSays()
    {
        QCOMPARE(CullEditorDiscovery::splitExec(u"gimp-2.10 %U"_s), (QStringList{u"gimp-2.10"_s, u"%f"_s}));
        QCOMPARE(CullEditorDiscovery::splitExec(u"/usr/bin/flatpak run --branch=stable org.gimp.GIMP @@u %U @@"_s),
                 (QStringList{u"/usr/bin/flatpak"_s, u"run"_s, u"--branch=stable"_s, u"org.gimp.GIMP"_s, u"@@u"_s, u"%f"_s, u"@@"_s}));
        QCOMPARE(CullEditorDiscovery::splitExec(u"\"/opt/My Editor/bin/edit\" --new %f %i"_s),
                 (QStringList{u"/opt/My Editor/bin/edit"_s, u"--new"_s, u"%f"_s}));
        QCOMPARE(CullEditorDiscovery::splitExec(u"darktable --conf \"a\\\"b\" 100%%"_s),
                 (QStringList{u"darktable"_s, u"--conf"_s, u"a\"b"_s, u"100%"_s}));
    }

    void desktopEntries()
    {
        const auto editor = CullEditorDiscovery::fromDesktopEntry(u"org.kde.krita.desktop"_s,
            u"[Desktop Entry]\nType=Application\nName=Krita\nName[de]=Krita\nExec=krita %F\n[Desktop Action New]\nExec=krita --new\n"_s);
        QVERIFY(editor);
        QCOMPARE(editor->name, u"Krita"_s);
        QCOMPARE(editor->program, u"krita"_s);
        QCOMPARE(CullEditorDiscovery::arguments(*editor, u"/tmp/a b.jpg"_s), (QStringList{u"/tmp/a b.jpg"_s}));
        QVERIFY(!CullEditorDiscovery::fromDesktopEntry(u"x.desktop"_s, u"[Desktop Entry]\nName=X\nExec=x\nNoDisplay=true\n"_s));
        QVERIFY(!CullEditorDiscovery::fromDesktopEntry(u"y.desktop"_s, u"[Desktop Entry]\nName=Y\n"_s));
        // Without a file field code the file is appended.
        const ExternalEditor plain{u"p"_s, u"P"_s, u"/bin/p"_s, {u"--open"_s}};
        QCOMPARE(CullEditorDiscovery::arguments(plain, u"/f.jpg"_s), (QStringList{u"--open"_s, u"/f.jpg"_s}));
    }

    void copyNames()
    {
        QCOMPARE(CullEditorDiscovery::copyName(u"IMG_1"_s, u"jpg"_s, 1), u"IMG_1 (edited).jpg"_s);
        QCOMPARE(CullEditorDiscovery::copyName(u"IMG_1"_s, u"tif"_s, 3), u"IMG_1 (edited 3).tif"_s);
        QCOMPARE(CullEditorDiscovery::copyName(u"README"_s, QString(), 1), u"README (edited)"_s);
    }
};

QTEST_GUILESS_MAIN(TestCullEditors)
#include "test_cull_editors.moc"
