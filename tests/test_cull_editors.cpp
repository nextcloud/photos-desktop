// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// photographer: "Edit in…" — desktop entries of the editors, their command lines, the names of saved copies, the
// private folder of the copies and which files saved beside them are uploaded.

#include "core/CullEditors.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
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

    void onlyPhotosSavedBesideAreUploaded()
    {
        QVERIFY(CullEditorDiscovery::isExport(u"IMG_1.jpg"_s));
        QVERIFY(CullEditorDiscovery::isExport(u"IMG_1.TIF"_s));
        QVERIFY(CullEditorDiscovery::isExport(u"IMG_1.png"_s));
        // darktable's and RawTherapee's sidecars, hidden files and videos stay local.
        QVERIFY(!CullEditorDiscovery::isExport(u"IMG_1.CR2.xmp"_s));
        QVERIFY(!CullEditorDiscovery::isExport(u"IMG_1.jpg.pp3"_s));
        QVERIFY(!CullEditorDiscovery::isExport(u".IMG_1.jpg"_s));
        QVERIFY(!CullEditorDiscovery::isExport(u"IMG_1.mov"_s));
        QVERIFY(!CullEditorDiscovery::isExport(u"IMG_1.xcf"_s));
    }

    void copiesGoIntoAPrivateFolder()
    {
        QTemporaryDir dir;
        const QString fresh = dir.filePath(u"fresh"_s);
        QVERIFY(CullEditorDiscovery::makePrivateFolder(fresh));
        QVERIFY(QFileInfo(fresh).isDir());
        QVERIFY(CullEditorDiscovery::makePrivateFolder(fresh)); // again: it is ours
        // Not a folder, or a link to one: refused.
        QFile file(dir.filePath(u"file"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QVERIFY(!CullEditorDiscovery::makePrivateFolder(file.fileName()));
        const QString link = dir.filePath(u"link"_s);
        QVERIFY(QFile::link(fresh, link));
        QVERIFY(!CullEditorDiscovery::makePrivateFolder(link));
#ifdef Q_OS_UNIX
        const auto owner = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
        QCOMPARE(QFile::permissions(fresh) & ~(QFile::ReadUser | QFile::WriteUser | QFile::ExeUser), owner);
        // Others may write to it: refused (somebody may have put things there).
        const QString open = dir.filePath(u"open"_s);
        QVERIFY(QDir().mkdir(open));
        QVERIFY(QFile::setPermissions(open, owner | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther));
        QVERIFY(!CullEditorDiscovery::makePrivateFolder(open));
        // Others may only read it (an older version's umask): closed.
        const QString readable = dir.filePath(u"readable"_s);
        QVERIFY(QDir().mkdir(readable));
        QVERIFY(QFile::setPermissions(readable,
                                      owner | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));
        QVERIFY(CullEditorDiscovery::makePrivateFolder(readable));
        QCOMPARE(QFile::permissions(readable) & ~(QFile::ReadUser | QFile::WriteUser | QFile::ExeUser), owner);
#endif
        const QString root = CullEditorDiscovery::privateRoot();
        QVERIFY(!root.isEmpty());
        QVERIFY(!root.startsWith(u"/tmp/nextcloud-photos-edit"_s));
    }
};

QTEST_GUILESS_MAIN(TestCullEditors)
#include "test_cull_editors.moc"
