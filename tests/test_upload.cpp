// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "backup/LocalFiles.h"
#include "core/LocalFiles.h"
#include "core/ShellIntegration.h"
#include "core/Uploads.h"
#include "net/Uploader.h"

#include "ThreadCpuTimer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

static void touch(const QString &path, const QByteArray &content = "x")
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

class TestUpload : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void numberedNames()
    {
        using net::Uploader;
        QCOMPARE(Uploader::numberedName(u"IMG_1.jpg"_s, 1), u"IMG_1.jpg"_s);
        QCOMPARE(Uploader::numberedName(u"IMG_1.jpg"_s, 2), u"IMG_1 (2).jpg"_s);
        QCOMPARE(Uploader::numberedName(u"archive.tar.gz"_s, 3), u"archive.tar (3).gz"_s);
        QCOMPARE(Uploader::numberedName(u"README"_s, 2), u"README (2)"_s);
        QCOMPARE(Uploader::numberedName(u".hidden"_s, 2), u".hidden (2)"_s);
    }

    void fileIdHeader()
    {
        using net::Uploader;
        QCOMPARE(Uploader::parseFileId("00000123ocabcdef"), std::optional<FileId>(123));
        QCOMPARE(Uploader::parseFileId("42"), std::optional<FileId>(42));
        QVERIFY(!Uploader::parseFileId("oc123"));
        QVERIFY(!Uploader::parseFileId(""));
    }

    void chunks()
    {
        using net::Uploader;
        const qint64 mb = 1024 * 1024;
        QCOMPARE(Uploader::effectiveChunkSize(25 * mb, 10 * mb), 10 * mb);
        // 10 000 chunks at most: a 200 GB file needs bigger chunks.
        const qint64 huge = 200'000 * mb;
        QVERIFY(Uploader::effectiveChunkSize(huge, 10 * mb) * 10'000 >= huge);
        QCOMPARE(Uploader::chunkCount(25 * mb, 10 * mb), 3);
        QCOMPARE(Uploader::chunkCount(20 * mb, 10 * mb), 2);
        QCOMPARE(Uploader::chunkCount(0, 10 * mb), 1);
        // The same file to the same place: the same upload folder (an interrupted upload continues); else another.
        const QString a = Uploader::uploadFolderName(u"/Photos/a.jpg"_s, 25 * mb, 10 * mb, u"abc"_s);
        QCOMPARE(a, Uploader::uploadFolderName(u"/Photos/a.jpg"_s, 25 * mb, 10 * mb, u"abc"_s));
        QVERIFY(a != Uploader::uploadFolderName(u"/Photos/a (2).jpg"_s, 25 * mb, 10 * mb, u"abc"_s));
        QVERIFY(a.startsWith(u"photos-"_s));
        QCOMPARE(a.size(), 7 + 32);
    }

    void paths()
    {
        using net::Uploader;
        QCOMPARE(Uploader::joinPath(u"/Photos"_s, u"a.jpg"_s), u"/Photos/a.jpg"_s);
        QCOMPARE(Uploader::joinPath(u"Photos/"_s, u"a.jpg"_s), u"/Photos/a.jpg"_s);
        QCOMPARE(Uploader::joinPath(u""_s, u"a.jpg"_s), u"/a.jpg"_s);
    }

    void pendingUploadsGoOnlyToTheirAccount()
    {
        using core::Uploads;
        using R = Uploads::Route;
        const QStringList accounts{u"alice@a"_s, u"bob@b"_s};
        // Asked for while alice was open but signed out: never into bob's account.
        QCOMPARE(Uploads::route(u"alice@a"_s, u"bob@b"_s, true, accounts), R::Keep);
        QCOMPARE(Uploads::route(u"alice@a"_s, u"alice@a"_s, false, accounts), R::Keep); // still signed out
        QCOMPARE(Uploads::route(u"alice@a"_s, u"alice@a"_s, true, accounts), R::Send);
        QCOMPARE(Uploads::route(u"alice@a"_s, {}, false, accounts), R::Keep); // no account open
        // Asked for before any account was open: the first one signed in.
        QCOMPARE(Uploads::route({}, u"bob@b"_s, true, accounts), R::Send);
        QCOMPARE(Uploads::route({}, u"bob@b"_s, false, accounts), R::Keep);
        // Its account was removed: dropped.
        QCOMPARE(Uploads::route(u"carol@c"_s, u"bob@b"_s, true, accounts), R::Drop);
        QCOMPARE(Uploads::route(u"carol@c"_s, {}, false, accounts), R::Drop);
    }

    void checksum()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(u"abc.txt"_s);
        touch(file, "abc");
        QCOMPARE(net::Uploader::sha256(file), u"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"_s);
        QVERIFY(net::Uploader::sha256(dir.filePath(u"missing"_s)).isEmpty());
        auto cancel = std::make_shared<net::CancelToken>();
        cancel->cancel();
        QVERIFY(net::Uploader::sha256(file, cancel).isEmpty());
    }

    void mediaFiles()
    {
        using core::LocalFiles::isMedia;
        QVERIFY(isMedia(u"IMG_1.JPG"_s));
        QVERIFY(isMedia(u"IMG_1.heic"_s));
        QVERIFY(isMedia(u"DSC_1.NEF"_s));
        QVERIFY(isMedia(u"clip.mov"_s));
        QVERIFY(isMedia(u"clip.mp4"_s));
        QVERIFY(!isMedia(u"notes.txt"_s));
        QVERIFY(!isMedia(u"logo.svg"_s));
        QVERIFY(!isMedia(u"Makefile"_s));
        QVERIFY(core::LocalFiles::isVideo(u"clip.MOV"_s));
        QVERIFY(!core::LocalFiles::isVideo(u"IMG_1.jpg"_s));
        // Manual uploads take exactly what the backup takes (one classifier), with paths too.
        for (const auto &ext :
             {u"jpg"_s, u"heic"_s, u"dng"_s, u"cr3"_s, u"nef"_s, u"arw"_s, u"mp4"_s, u"mov"_s, u"m4v"_s, u"3gp"_s,
              u"webp"_s, u"avif"_s, u"png"_s, u"gif"_s, u"tiff"_s, u"xmp"_s, u"aae"_s, u"bmp"_s, u"svg"_s}) {
            const QString name = u"/a.b/IMG_1."_s + ext;
            const auto kind = backup::LocalFiles::kindOf(u"IMG_1."_s + ext);
            QCOMPARE(isMedia(name), kind.has_value());
            QCOMPARE(core::LocalFiles::isVideo(name), kind == MediaKind::Video);
        }
        QVERIFY(!isMedia(u"IMG_1.xmp"_s));
        QVERIFY(!isMedia(u"IMG_1.aae"_s));
    }

    void expandForUpload()
    {
        QTemporaryDir dir;
        const QString trip = dir.filePath(u"Trip"_s);
        touch(trip + u"/IMG_10.jpg"_s);
        touch(trip + u"/IMG_2.jpg"_s);
        touch(trip + u"/notes.txt"_s);
        touch(trip + u"/.hidden.jpg"_s);
        touch(trip + u"/Day 1/a.heic"_s);
        touch(trip + u"/.thumbs/t.jpg"_s);
        touch(trip + u"/Skip/.nomedia"_s);
        touch(trip + u"/Skip/s.jpg"_s);
        const QString single = dir.filePath(u"single.png"_s);
        touch(single);
        touch(dir.filePath(u"doc.pdf"_s));

        const auto sources = core::LocalFiles::expandForUpload(
            {QUrl::fromLocalFile(trip).toString(), single, dir.filePath(u"doc.pdf"_s), trip + u"/IMG_2.jpg"_s, u"https://example.com/x.jpg"_s});
        QStringList got;
        for (const auto &source : sources)
            got.append(QDir(dir.path()).relativeFilePath(source.path) + u" → "_s + source.subfolder);
        const QStringList expected{u"Trip/IMG_2.jpg → Trip"_s, u"Trip/IMG_10.jpg → Trip"_s, u"Trip/Day 1/a.heic → Trip/Day 1"_s,
                                   u"single.png → "_s};
        QCOMPARE(got, expected);
    }

    void duplicatesAreLeftOutInOrderAndFast()
    {
        using core::LocalFiles::UploadSource;
        // The first of each file stays, where it was.
        const std::vector<UploadSource> mixed{{u"/p/b.jpg"_s, u"Trip"_s}, {u"/p/a.jpg"_s, {}},     {u"/p/b.jpg"_s, {}},
                                              {u"/p/c.jpg"_s, {}},        {u"/p/a.jpg"_s, u"X"_s}, {u"/p/B.jpg"_s, {}}};
        const std::vector<UploadSource> expected{
            {u"/p/b.jpg"_s, u"Trip"_s}, {u"/p/a.jpg"_s, {}}, {u"/p/c.jpg"_s, {}}, {u"/p/B.jpg"_s, {}}};
        QCOMPARE(core::LocalFiles::uniqueSources(mixed), expected);
        QVERIFY(core::LocalFiles::uniqueSources({}).empty());

        // A big folder dropped together with some of its files: comparing each file with every one before it took
        // many seconds for this many (the window froze); it is linear now.
        std::vector<UploadSource> many;
        many.reserve(60'000);
        for (int i = 0; i < 50'000; ++i)
            many.push_back(
                {u"/Volumes/Photos/2024/Summer holiday/IMG_%1.jpg"_s.arg(i, 6, 10, QChar(u'0')), u"Summer holiday"_s});
        for (int i = 0; i < 10'000; ++i)
            many.push_back({u"/Volumes/Photos/2024/Summer holiday/IMG_%1.jpg"_s.arg(i * 5, 6, 10, QChar(u'0')), {}});
        ThreadCpuTimer timer;
        timer.start();
        const auto unique = core::LocalFiles::uniqueSources(many);
        const auto elapsed = timer.elapsed();
        qInfo() << "deduplicating 60 000 upload sources:" << elapsed << "ms";
        QVERIFY2(elapsed < 1000, qPrintable(QString::number(elapsed)));
        QCOMPARE(unique.size(), size_t(50'000));
        for (size_t i = 0; i < unique.size(); i += 997)
            QCOMPARE(unique[i], many[i]); // still in order
    }

    void foldersAmongTheDroppedEntries()
    {
        QTemporaryDir dir;
        touch(dir.filePath(u"Trip/a.jpg"_s));
        touch(dir.filePath(u"b.jpg"_s));
        using core::LocalFiles::hasFolder;
        QVERIFY(!hasFolder({}));
        QVERIFY(!hasFolder({dir.filePath(u"b.jpg"_s), dir.filePath(u"missing.jpg"_s), u"https://example.com/x"_s}));
        QVERIFY(hasFolder({dir.filePath(u"b.jpg"_s), QUrl::fromLocalFile(dir.filePath(u"Trip"_s)).toString()}));
    }

    void neighbours()
    {
        QTemporaryDir dir;
        for (const auto &name : {u"b10.jpg"_s, u"B2.png"_s, u"a1.heic"_s, u"z.txt"_s, u".x.jpg"_s, u"clip.mp4"_s})
            touch(dir.filePath(name));
        const auto files = core::LocalFiles::neighbours(dir.filePath(u"B2.png"_s));
        QStringList names;
        for (const auto &file : files)
            names.append(QFileInfo(file).fileName());
        QCOMPARE(names, (QStringList{u"a1.heic"_s, u"B2.png"_s, u"b10.jpg"_s, u"clip.mp4"_s}));
    }

    void fileInfoWithoutExif()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(u"plain.png"_s);
        QImage image(40, 30, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(file));
        const auto info = core::LocalFiles::fileInfo(file);
        QCOMPARE(info.value(u"name"_s).toString(), u"plain.png"_s);
        QCOMPARE(info.value(u"width"_s).toInt(), 40);
        QCOMPARE(info.value(u"height"_s).toInt(), 30);
        QCOMPARE(info.value(u"dateFromExif"_s).toBool(), false);
        QVERIFY(info.value(u"date"_s).toDouble() > 0);
    }

    void presenceSearch()
    {
        const net::ServerConnection connection(QUrl(u"https://cloud.example.com"_s), u"alice"_s, u"alice"_s, u"secret"_s);
        const auto search = core::LocalFiles::presenceSearch(connection, {u"/Photos"_s, u"/Camera & Co"_s}, u"IMG <1>.jpg"_s, 12345);
        const QString body = QString::fromUtf8(search.body());
        QVERIFY(body.contains(u"<d:href>/files/alice/Photos</d:href>"_s));
        QVERIFY(body.contains(u"<d:href>/files/alice/Camera &amp; Co</d:href>"_s));
        QVERIFY(body.contains(u"<d:eq><d:prop><d:displayname/></d:prop><d:literal>IMG &lt;1&gt;.jpg</d:literal></d:eq>"_s));
        QVERIFY(body.contains(u"<d:eq><d:prop><oc:size/></d:prop><d:literal>12345</d:literal></d:eq>"_s));
    }

    void shellIntegration()
    {
        QCOMPARE(core::ShellIntegration::withCommand(u"TryExec=nextcloud-photos\nExec=nextcloud-photos --upload %F\n"_s, u"/opt/x/app"_s),
                 u"TryExec=nextcloud-photos\nExec=/opt/x/app --upload %F\n"_s);
        QCOMPARE(core::ShellIntegration::withCommand(u"exec nextcloud-photos --upload -- \"$@\"\n"_s, u"flatpak run com.nextcloud.photos"_s),
                 u"exec flatpak run com.nextcloud.photos --upload -- \"$@\"\n"_s);

        QTemporaryDir dir;
        core::ShellIntegration shell(dir.path(), u"/usr/bin/nextcloud-photos-test"_s);
        QVERIFY(!shell.nautilusInstalled());
        QVERIFY(shell.installNautilusScript());
        QVERIFY(shell.nautilusInstalled());
        QFile script(shell.nautilusPath());
        QVERIFY(script.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(script.readAll());
        script.close(); // Windows cannot remove a file that is still open
        QVERIFY(text.startsWith(u"#!/bin/sh"_s));
        QVERIFY(text.contains(u"exec /usr/bin/nextcloud-photos-test --upload -- \"$@\""_s));
#ifndef Q_OS_WIN // Windows has no executable bit (the Nautilus script is Linux-only anyway)
        QVERIFY(QFileInfo(shell.nautilusPath()).isExecutable());
#endif
        QVERIFY(shell.installDolphinServiceMenu());
        QFile menu(shell.dolphinPath());
        QVERIFY(menu.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(menu.readAll()).contains(u"Exec=/usr/bin/nextcloud-photos-test --upload %F"_s));
        menu.close();
        QVERIFY(shell.removeNautilusScript());
        QVERIFY(!shell.nautilusInstalled());

        // Inside Flatpak the files would land in the sandbox: nothing to offer, installing fails.
        qputenv("FLATPAK_ID", "com.nextcloud.photos");
        QVERIFY(core::ShellIntegration::sandboxed());
        QVERIFY(!shell.available());
        QVERIFY(!shell.installNautilusScript());
        QVERIFY(!shell.nautilusInstalled());
        QCOMPARE(core::ShellIntegration::launcherCommand(), u"flatpak run com.nextcloud.photos"_s);
        qunsetenv("FLATPAK_ID");
        QVERIFY(!core::ShellIntegration::sandboxed());
#ifdef Q_OS_LINUX
        QVERIFY(shell.available());
#endif
    }
};

QTEST_GUILESS_MAIN(TestUpload)
#include "test_upload.moc"
