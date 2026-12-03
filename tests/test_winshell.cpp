// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-shell: Explorer integration (command lines of the Explorer command, batching of launches, the single-instance
// start), photos dragged out (names, the Windows FileGroupDescriptorW), and the local viewer's Live Photo pairs,
// lossless rotation and "Show in Library" (SPEC-2026-11-27 §8.4, §8.5, SPEC §6.4).

#include "ShellCommandLine.h"
#include "core/LocalViewLibrary.h"
#include "core/LocalViewLive.h"
#include "core/LocalViewRotate.h"
#include "core/ShellInstance.h"
#include "core/ShellUploadBatcher.h"
#include "domain/ShellDragOut.h"
#include "store/AccountStore.h"
#include "store/Sqlite.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QLocalServer>
#include <QTemporaryDir>
#include <QtEndian>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace ncp;

namespace {

QByteArray fixture(const char *name)
{
    QFile file(QFINDTESTDATA(QString::fromLatin1("fixtures/") + QString::fromLatin1(name)));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture %s", name);
    return file.readAll();
}

void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

QByteArray box(const char *type, const QByteArray &payload)
{
    QByteArray result(4, '\0');
    qToBigEndian(quint32(8 + payload.size()), result.data());
    return result + QByteArray(type, 4) + payload;
}

/// A JPEG as Qt writes it: SOI, JFIF APP0, no Exif.
QByteArray plainJpeg(int width = 40, int height = 20)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(Qt::red);
    // The four left columns blue: the orientation shows where they end up.
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < 4; ++x)
            image.setPixelColor(x, y, Qt::blue);
    }
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPEG", 95);
    return data;
}

/// An APP1 segment with "Exif\0\0" and the TIFF bytes.
QByteArray exifSegment(const QByteArray &tiff)
{
    QByteArray segment("\xff\xe1\0\0Exif\0\0", 10);
    segment += tiff;
    qToBigEndian(quint16(segment.size() - 2), segment.data() + 2);
    return segment;
}

/// Little-endian TIFF with IFD0 = { Make "Apple" } (no orientation).
QByteArray tiffWithMake()
{
    QByteArray tiff("II*\0\x08\0\0\0", 8);
    QByteArray ifd(2 + 12 + 4, '\0');
    qToLittleEndian(quint16(1), ifd.data());
    qToLittleEndian(quint16(0x010f), ifd.data() + 2);
    qToLittleEndian(quint16(2), ifd.data() + 4);
    qToLittleEndian(quint32(6), ifd.data() + 6);
    qToLittleEndian(quint32(26), ifd.data() + 10);
    tiff += ifd;
    tiff += QByteArray("Apple\0", 6);
    return tiff;
}

/// Inserts a segment after SOI and APP0.
QByteArray withSegment(const QByteArray &jpeg, const QByteArray &segment)
{
    const int app0Length = qFromBigEndian<quint16>(jpeg.constData() + 4);
    const int at = 2 + 2 + app0Length;
    return jpeg.left(at) + segment + jpeg.mid(at);
}

QSize decodedSize(const QByteArray &jpeg)
{
    QBuffer buffer;
    buffer.setData(jpeg);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "jpeg");
    reader.setAutoTransform(true);
    return reader.read().size();
}

/// The Make string of IFD0 (little-endian TIFF in the first Exif segment).
QString makeOf(const QByteArray &jpeg)
{
    const auto info = core::LocalViewRotate::readJpeg(jpeg);
    if (!info.hasExif)
        return {};
    const qint64 tiff = info.tiffStart;
    const quint32 ifd = qFromLittleEndian<quint32>(jpeg.constData() + tiff + 4);
    const int count = qFromLittleEndian<quint16>(jpeg.constData() + tiff + ifd);
    for (int i = 0; i < count; ++i) {
        const char *entry = jpeg.constData() + tiff + ifd + 2 + i * 12;
        if (qFromLittleEndian<quint16>(entry) == 0x010f)
            return QString::fromLatin1(jpeg.constData() + tiff + qFromLittleEndian<quint32>(entry + 8));
    }
    return {};
}

MediaItem mediaItem(FileId id, const QString &path, qint64 size, std::optional<double> captured = std::nullopt)
{
    MediaItem item;
    item.fileId = id;
    item.path = path;
    item.name = path.section(u'/', -1);
    item.mimeType = u"image/jpeg"_s;
    item.size = size;
    item.etag = u"e"_s + QString::number(id);
    item.modifiedAt = 1'700'000'000;
    item.capturedAt = captured;
    return item;
}

} // namespace

class TestWinShell : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // MARK: Explorer command lines (shell/windows/ShellCommandLine.h)

    void quoting()
    {
        using ncp::shell::quoteArgument;
        QCOMPARE(quoteArgument(L"C:\\Photos\\IMG_1.jpg"), std::wstring(L"C:\\Photos\\IMG_1.jpg"));
        QCOMPARE(quoteArgument(L"C:\\My Photos\\IMG 1.jpg"), std::wstring(L"\"C:\\My Photos\\IMG 1.jpg\""));
        QCOMPARE(quoteArgument(L""), std::wstring(L"\"\""));
        // Backslashes before a quote and at the end are doubled (CommandLineToArgvW reads them back).
        QCOMPARE(quoteArgument(L"C:\\My Photos\\"), std::wstring(L"\"C:\\My Photos\\\\\""));
        QCOMPARE(quoteArgument(L"say \"hi\""), std::wstring(L"\"say \\\"hi\\\"\""));
        QCOMPARE(quoteArgument(L"a\\\"b"), std::wstring(L"\"a\\\\\\\"b\""));
    }

    void commandLinesSplit()
    {
        const std::wstring exe = L"C:\\Program Files\\Nextcloud Photos\\nextcloud-photos.exe";
        const auto one = ncp::shell::commandLines(exe, {L"--upload", L"--"}, {L"C:\\a.jpg", L"C:\\b c.jpg"});
        QCOMPARE(one.size(), size_t(1));
        QCOMPARE(one[0], std::wstring(L"\"C:\\Program Files\\Nextcloud Photos\\nextcloud-photos.exe\" --upload -- C:\\a.jpg \"C:\\b c.jpg\""));
        // A selection that does not fit one command line is split; every path is in exactly one.
        std::vector<std::wstring> paths;
        for (int i = 0; i < 300; ++i)
            paths.push_back(L"C:\\Users\\someone\\Pictures\\Holiday 2026\\IMG_" + std::to_wstring(1000 + i) + L".jpg");
        const auto lines = ncp::shell::commandLines(exe, {L"--upload", L"--"}, paths, 4000);
        QVERIFY(lines.size() > 1);
        size_t found = 0;
        for (const auto &line : lines) {
            QVERIFY(line.size() <= 4000);
            QVERIFY(line.rfind(L"\"C:\\Program Files\\Nextcloud Photos\\nextcloud-photos.exe\" --upload -- ", 0) == 0);
            for (const auto &path : paths)
                found += line.find(L"\"" + path + L"\"") != std::wstring::npos;
        }
        QCOMPARE(found, paths.size());
        QVERIFY(ncp::shell::commandLines(exe, {L"--upload"}, {}).empty());
    }

    // MARK: Launches that come at once

    void batcherCollects()
    {
        QList<std::tuple<QStringList, QString, QString>> calls;
        core::ShellUploadBatcher batcher([&calls](const QStringList &paths, const QString &album, const QString &folder) {
            calls.append({paths, album, folder});
        }, 150, 2000);
        batcher.add({u"/a.jpg"_s});
        QTest::qWait(30);
        batcher.add({u"/b.jpg"_s, u"/a.jpg"_s});
        QTest::qWait(30);
        batcher.add({u"/c.jpg"_s});
        batcher.add({u"/d.jpg"_s}, u"Trip"_s);
        QCOMPARE(calls.size(), 0);
        QTRY_COMPARE(calls.size(), 2);
        QCOMPARE(std::get<0>(calls[0]), (QStringList{u"/a.jpg"_s, u"/b.jpg"_s, u"/c.jpg"_s}));
        QCOMPARE(std::get<1>(calls[1]), u"Trip"_s);
        QCOMPARE(batcher.pendingBatches(), 0);
    }

    void batcherWaitsAtMost()
    {
        int calls = 0;
        core::ShellUploadBatcher batcher([&calls](const QStringList &, const QString &, const QString &) { ++calls; }, 200, 300);
        QElapsedTimer timer;
        timer.start();
        // Arrivals every 100 ms keep the quiet time from running out; the maximum wait still flushes.
        while (calls == 0 && timer.elapsed() < 2000) {
            batcher.add({u"/x%1.jpg"_s.arg(timer.elapsed())});
            QTest::qWait(100);
        }
        QCOMPARE(calls, 1);
        QVERIFY(timer.elapsed() < 1000);
    }

    void singleInstanceStart()
    {
        const QString name = u"ncp-test-winshell-%1"_s.arg(QCoreApplication::applicationPid());
        QFile::remove(core::ShellInstance::lockPath(name));
        // Nobody runs: this process becomes the instance and holds the lock.
        auto first = core::ShellInstance::connectOrLock(name, 300);
        QVERIFY(first.isInstance());
        QVERIFY(first.lock && first.lock->isLocked());
        // Another launch while the instance is starting (lock held, no server yet): it waits, then gives up.
        QElapsedTimer timer;
        timer.start();
        auto second = core::ShellInstance::connectOrLock(name, 400);
        QVERIFY(second.isInstance());
        QVERIFY(!second.lock);
        QVERIFY(timer.elapsed() >= 400);
        // Once the instance listens, a launch connects to it.
        QLocalServer::removeServer(name);
        QLocalServer server;
        QVERIFY(server.listen(name));
        auto third = core::ShellInstance::connectOrLock(name, 2000);
        QVERIFY(!third.isInstance());
        QCOMPARE(third.socket->state(), QLocalSocket::ConnectedState);
        // The lock goes with the instance.
        first.lock.reset();
        server.close();
        auto fourth = core::ShellInstance::connectOrLock(name, 300);
        QVERIFY(fourth.isInstance());
        QVERIFY(fourth.lock);
    }

    void handOverFraming()
    {
        using core::ShellInstance::HandOver;
        // A Linux file name may hold a newline: it stays one item and never becomes a link or a command.
        HandOver show;
        show.kind = HandOver::Kind::Show;
        show.items = {u"/home/me/a\nnc://login/server:https://evil.example&user:x&password:y"_s, u"/home/me/b.jpg"_s,
                      u"nextcloudphotos://album/1"_s};
        const QByteArray line = core::ShellInstance::encode(show);
        QVERIFY(line.endsWith('\n'));
        QCOMPARE(line.count('\n'), 1);
        const auto decoded = core::ShellInstance::decode(line);
        QVERIFY(decoded);
        QCOMPARE(decoded->kind, HandOver::Kind::Show);
        QCOMPARE(decoded->items, show.items);

        // An upload with album and folder (tabs and newlines in them stay theirs).
        HandOver upload;
        upload.kind = HandOver::Kind::Upload;
        upload.items = {u"C:\\Users\\me\\IMG 1.jpg"_s};
        upload.album = u"Trip\tshow"_s;
        upload.folder = u"/Photos/\nshow"_s;
        const auto uploaded = core::ShellInstance::decode(core::ShellInstance::encode(upload));
        QVERIFY(uploaded);
        QCOMPARE(uploaded->kind, HandOver::Kind::Upload);
        QCOMPARE(uploaded->items, upload.items);
        QCOMPARE(uploaded->album, upload.album);
        QCOMPARE(uploaded->folder, upload.folder);

        HandOver automation;
        automation.kind = HandOver::Kind::Automation;
        automation.command = u"screenshot /tmp/a b.png"_s;
        const auto automated = core::ShellInstance::decode(core::ShellInstance::encode(automation));
        QVERIFY(automated);
        QCOMPARE(automated->kind, HandOver::Kind::Automation);
        QCOMPARE(automated->command, automation.command);

        // Nothing without the line end (a hand-over in pieces); the old line protocol and junk are refused.
        QVERIFY(!core::ShellInstance::decode(line.left(line.size() - 1)));
        QVERIFY(!core::ShellInstance::decode(QByteArray()));
        QCOMPARE(core::ShellInstance::decode("/home/me/a.jpg\nshow\n")->kind, HandOver::Kind::Invalid);
        QCOMPARE(core::ShellInstance::decode("automation\tscreenshot x\n")->kind, HandOver::Kind::Invalid);
        QCOMPARE(core::ShellInstance::decode("{\"command\":\"login\"}\n")->kind, HandOver::Kind::Invalid);
        QCOMPARE(core::ShellInstance::decode("{\"command\":\"show\",\"items\":[1]}\n")->kind, HandOver::Kind::Invalid);
        QCOMPARE(core::ShellInstance::decode("{\"command\":\"automation\"}\n")->kind, HandOver::Kind::Invalid);
        QCOMPARE(core::ShellInstance::decode("[]\n")->kind, HandOver::Kind::Invalid);
    }

    void privateServerName()
    {
#ifdef Q_OS_WIN
        // The user's SID in the pipe's name, the profile after it.
        const QString name = core::ShellInstance::serverName(u"test"_s);
        QVERIFY2(name.startsWith(u"com.nextcloud.photos-S-1-"_s), qPrintable(name));
        QVERIFY(name.endsWith(u"-test"_s));
        QVERIFY(core::ShellInstance::runtimeDirectory().isEmpty());
#else
        const QByteArray savedRuntime = qgetenv("XDG_RUNTIME_DIR");
        const bool hadRuntime = qEnvironmentVariableIsSet("XDG_RUNTIME_DIR");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto privateOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
        // A private $XDG_RUNTIME_DIR holds the socket and its lock.
        QVERIFY(QFile::setPermissions(dir.path(), privateOnly));
        qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
        const QString name = core::ShellInstance::serverName(u"test"_s);
        QCOMPARE(name, QDir(dir.path()).absolutePath() + u"/nextcloud-photos-test.sock"_s);
        QCOMPARE(core::ShellInstance::lockPath(name), name + u".lock"_s);
        // One others can enter is not used; the fallback is a folder private to the user.
        QVERIFY(QFile::setPermissions(dir.path(), privateOnly | QFileDevice::ReadOther | QFileDevice::ExeOther |
                                                      QFileDevice::WriteOther));
        const QString fallback = core::ShellInstance::runtimeDirectory();
        QVERIFY(!fallback.isEmpty());
        QVERIFY(!fallback.startsWith(QDir(dir.path()).absolutePath()));
        const QFileInfo info(fallback);
        QVERIFY(info.isDir());
        QCOMPARE(info.permissions() & ~(QFileDevice::ReadUser | QFileDevice::WriteUser | QFileDevice::ExeUser),
                 privateOnly);
        if (hadRuntime)
            qputenv("XDG_RUNTIME_DIR", savedRuntime);
        else
            qunsetenv("XDG_RUNTIME_DIR");
#endif
    }

    void listenForTheUserOnly()
    {
        QLocalServer server;
        QVERIFY(!core::ShellInstance::listen(server, QString())); // no private place: no server, no hand-over
        QVERIFY(!server.isListening());
        const QString name = core::ShellInstance::serverName(u"t%1"_s.arg(QCoreApplication::applicationPid()));
        QVERIFY(!name.isEmpty());
        QVERIFY(core::ShellInstance::listen(server, name));
        QVERIFY(server.socketOptions().testFlag(QLocalServer::UserAccessOption));
        // A launch of the same user hands over to it.
        auto start = core::ShellInstance::connectOrLock(name, 1000);
        QVERIFY(!start.isInstance());
        QVERIFY(!start.foreignServer);
        QVERIFY(server.waitForNewConnection(2000));
        auto *peer = server.nextPendingConnection();
        QVERIFY(peer);
        core::ShellInstance::HandOver message;
        message.kind = core::ShellInstance::HandOver::Kind::Show;
        message.items = {u"/tmp/x.jpg"_s};
        start.socket->write(core::ShellInstance::encode(message));
        QVERIFY(start.socket->waitForBytesWritten(1000));
        QTRY_VERIFY(peer->bytesAvailable() > 0 || peer->waitForReadyRead(100));
        const auto received = core::ShellInstance::decode(peer->readAll());
        QVERIFY(received);
        QCOMPARE(received->items, message.items);
        server.close();
        QFile::remove(core::ShellInstance::lockPath(name));
    }

    // MARK: Drag out

    void dragNames()
    {
        using namespace domain::ShellDragOut;
        QCOMPARE(safeName(u"IMG_1.jpg"_s), u"IMG_1.jpg"_s);
        QCOMPARE(safeName(u"a/b:c?*.jpg"_s), u"a_b_c__.jpg"_s);
        QCOMPARE(safeName(u"Holiday. "_s), u"Holiday"_s);
        QCOMPARE(safeName(u"CON.jpg"_s), u"_CON.jpg"_s);
        QCOMPARE(safeName(u"nul"_s), u"_nul"_s);
        QCOMPARE(safeName(u""_s), u"photo"_s);
        QCOMPARE(safeName(u".hidden"_s), u"photo.hidden"_s);
        const QString longName = QString(300, u'x') + u".jpeg"_s;
        QCOMPARE(safeName(longName).size(), 200);
        QVERIFY(safeName(longName).endsWith(u".jpeg"_s));
        QCOMPARE(uniqueName(u"IMG_1.jpg"_s, {u"img_1.JPG"_s}), u"IMG_1 (2).jpg"_s);
        QCOMPARE(uniqueName(u"IMG_1.jpg"_s, {u"IMG_1.jpg"_s, u"IMG_1 (2).jpg"_s}), u"IMG_1 (3).jpg"_s);
        QCOMPARE(uniqueName(u"README"_s, {u"README"_s}), u"README (2)"_s);
    }

    void dragPlan()
    {
        using namespace domain::ShellDragOut;
        const std::vector<MediaItem> items{mediaItem(1, u"/Photos/IMG_1.jpg"_s, 100, 1'600'000'000),
                                           mediaItem(2, u"/Photos/Trip/IMG_1.jpg"_s, 200),
                                           mediaItem(3, u"/Photos/IMG_3.heic"_s, 300)};
        const auto entries = plan(items, [](const MediaItem &item) -> QString {
            if (item.fileId == 1)
                return u"/sync/Photos/IMG_1.jpg"_s; // the desktop client's copy: its own name
            if (item.fileId == 3)
                return u"/cache/originals/3-e3"_s; // a cached original: another name
            return {};
        });
        QCOMPARE(entries.size(), size_t(3));
        QCOMPARE(entries[0].name, u"IMG_1.jpg"_s);
        QVERIFY(entries[0].direct);
        QCOMPARE(entries[1].name, u"IMG_1 (2).jpg"_s);
        QVERIFY(entries[1].localSource.isEmpty());
        QCOMPARE(entries[1].remotePath, u"/Photos/Trip/IMG_1.jpg"_s);
        QVERIFY(!entries[2].direct);
        QCOMPARE(entries[0].timestamp, 1'600'000'000.0);
        QCOMPARE(downloadsNeeded(entries), 1);
    }

    void fileGroupDescriptorLayout()
    {
        using namespace domain::ShellDragOut;
        QCOMPARE(windowsFileTime(0), quint64(116444736000000000ULL));
        QCOMPARE(windowsFileTime(1.5), quint64(116444736015000000ULL));
        std::vector<Entry> entries(2);
        entries[0].name = u"IMG_1.jpg"_s;
        entries[0].size = 5'000'000'000LL; // above 4 GiB: the high part counts
        entries[0].timestamp = 0;
        entries[1].name = u"Ünïcødé 😀.heic"_s;
        entries[1].size = 1234;
        entries[1].timestamp = 1'700'000'000;
        const QByteArray data = fileGroupDescriptor(entries);
        QCOMPARE(data.size(), 4 + 2 * descriptorSize);
        QCOMPARE(qFromLittleEndian<quint32>(data.constData()), quint32(2));
        const char *first = data.constData() + 4;
        QCOMPARE(qFromLittleEndian<quint32>(first + descriptorFlagsOffset), descriptorFlags);
        QCOMPARE(qFromLittleEndian<quint32>(first + descriptorAttributesOffset), quint32(0x80));
        QCOMPARE(qFromLittleEndian<quint32>(first + descriptorSizeHighOffset), quint32(1));
        QCOMPARE(qFromLittleEndian<quint32>(first + descriptorSizeLowOffset), quint32(5'000'000'000LL - (1LL << 32)));
        const quint64 time = quint64(qFromLittleEndian<quint32>(first + descriptorWriteTimeOffset)) |
                             (quint64(qFromLittleEndian<quint32>(first + descriptorWriteTimeOffset + 4)) << 32);
        QCOMPARE(time, quint64(116444736000000000ULL));
        const char *second = first + descriptorSize;
        const auto *name = reinterpret_cast<const char16_t *>(second + descriptorNameOffset);
        QString read;
        for (int i = 0; i < descriptorNameChars && qFromLittleEndian<quint16>(name + i) != 0; ++i)
            read.append(QChar(qFromLittleEndian<quint16>(name + i)));
        QCOMPARE(read, entries[1].name);
        QCOMPARE(qFromLittleEndian<quint32>(second + descriptorSizeLowOffset), quint32(1234));
        // The name field ends with a terminating zero even for the longest names.
        entries[0].name = QString(400, u'a');
        const QByteArray longer = fileGroupDescriptor(entries);
        QCOMPARE(qFromLittleEndian<quint16>(longer.constData() + 4 + descriptorNameOffset + (descriptorNameChars - 1) * 2), quint16(0));
    }

    // MARK: Live Photo pairs

    void uuids()
    {
        using namespace core::LocalViewLive;
        QByteArray data("xx4C1D3A2E-0101-4E5B-9C55-7E57DA7A0101");
        data += '\0';
        data += "yy 4c1d3a2e-0101-4e5b-9c55-7e57da7a0101 4C1D3A2E-0101-4E5B-9C55-7E57DA7A0101";
        QCOMPARE(uuidsIn(data), QStringList{u"4C1D3A2E-0101-4E5B-9C55-7E57DA7A0101"_s});
        QVERIFY(uuidsIn("no identifier here").isEmpty());
    }

    void livePairs()
    {
        using namespace core::LocalViewLive;
        QTemporaryDir dir;
        const QByteArray id = "4C1D3A2E-0101-4E5B-9C55-7E57DA7A0101";
        const QByteArray other = "11111111-2222-3333-4444-555555555555";
        // A still whose Exif carries the identifier.
        writeFile(dir.filePath(u"IMG_0101.HEIC"_s), "....ftypheic....Apple" + id + "....");
        // The movie: ftyp, a large mdat (an unrelated UUID inside must not count), then moov with the identifier.
        const QByteArray movie = box("ftyp", "qt  \0\0\0\0qt  ") + box("mdat", QByteArray(4096, 'x') + other) +
                                 box("moov", box("meta", "com.apple.quicktime.content.identifier" + id));
        writeFile(dir.filePath(u"IMG_0101.MOV"_s), movie);
        QCOMPARE(motionIdentifiers(dir.filePath(u"IMG_0101.MOV"_s)), QStringList{QString::fromLatin1(id)});
        QCOMPARE(QFileInfo(motionFor(dir.filePath(u"IMG_0101.HEIC"_s))).fileName(), u"IMG_0101.MOV"_s);
        // A camera's clip of the same number with another identifier is no pair.
        writeFile(dir.filePath(u"DSC_0002.JPG"_s), "\xff\xd8 Exif " + other);
        writeFile(dir.filePath(u"DSC_0002.mov"_s), box("ftyp", "qt  ") + box("moov", id));
        QVERIFY(motionFor(dir.filePath(u"DSC_0002.JPG"_s)).isEmpty());
        // Without identifiers the names decide (lower-case suffixes too); a 64-bit box size is followed.
        writeFile(dir.filePath(u"export.jpg"_s), "\xff\xd8 no metadata");
        QByteArray large("\0\0\0\x01mdat", 8);
        QByteArray size64(8, '\0');
        qToBigEndian(quint64(16 + 100), size64.data());
        large += size64 + QByteArray(100, 'z');
        writeFile(dir.filePath(u"export.mov"_s), box("ftyp", "qt  ") + large + box("moov", "nothing"));
        QVERIFY(motionIdentifiers(dir.filePath(u"export.mov"_s)).isEmpty());
        QCOMPARE(QFileInfo(motionFor(dir.filePath(u"export.jpg"_s))).fileName(), u"export.mov"_s);
        // A video is never a still; a PNG neither.
        QVERIFY(motionFor(dir.filePath(u"IMG_0101.MOV"_s)).isEmpty());
        QVERIFY(!canBeStill(u"a.png"_s));

        // The folder as the viewer steps through it: the motion halves are left out, unless opened.
        const QStringList files{dir.filePath(u"DSC_0002.JPG"_s), dir.filePath(u"DSC_0002.mov"_s), dir.filePath(u"export.jpg"_s),
                                dir.filePath(u"export.mov"_s), dir.filePath(u"IMG_0101.HEIC"_s), dir.filePath(u"IMG_0101.MOV"_s)};
        QCOMPARE(withoutMotionHalves(files),
                 (QStringList{files[0], files[1], files[2], files[4]}));
        QCOMPARE(withoutMotionHalves(files, files[5]).size(), 5);
    }

    // MARK: Rotation

    void orientationTable()
    {
        using core::LocalViewRotate::rotated;
        for (int o = 1; o <= 8; ++o) {
            int value = o;
            for (int i = 0; i < 4; ++i)
                value = rotated(value, true);
            QCOMPARE(value, o);
            QCOMPARE(rotated(rotated(o, true), false), o);
        }
        QCOMPARE(rotated(1, true), 6);
        QCOMPARE(rotated(1, false), 8);
        QCOMPARE(rotated(6, true), 3);
        QCOMPARE(rotated(2, true), 7);
        QCOMPARE(core::LocalViewRotate::orientationForTurns(2), 3);
        QCOMPARE(core::LocalViewRotate::orientationForTurns(-1), 8);
    }

    void rotateWithoutExif()
    {
        using namespace core::LocalViewRotate;
        const QByteArray jpeg = plainJpeg();
        const auto info = readJpeg(jpeg);
        QVERIFY(info.isJpeg && info.understood && !info.hasExif);
        QCOMPARE(info.orientation, 1);
        const Plan plan = planJpeg(jpeg, true);
        QVERIFY(plan.ok);
        QVERIFY(plan.patches.isEmpty());
        const QByteArray turned = applied(jpeg, plan);
        QCOMPARE(readJpeg(turned).orientation, 6);
        QCOMPARE(decodedSize(turned), QSize(20, 40));
        // The scan data is untouched.
        QVERIFY(turned.endsWith(jpeg.mid(info.headerLength)));
    }

    void rotateWithOrientationTag()
    {
        using namespace core::LocalViewRotate;
        const QByteArray once = applied(plainJpeg(), planJpeg(plainJpeg(), true));
        const Plan plan = planJpeg(once, true);
        QVERIFY(plan.ok);
        QCOMPARE(plan.patches.size(), 1);
        QCOMPARE(plan.patches[0].bytes.size(), 2);
        const QByteArray twice = applied(once, plan);
        QCOMPARE(twice.size(), once.size());
        QCOMPARE(readJpeg(twice).orientation, 3);
        QCOMPARE(decodedSize(twice), QSize(40, 20));
        QCOMPARE(readJpeg(applied(twice, planJpeg(twice, false))).orientation, 6);
    }

    void rotateAddsTagToExistingExif()
    {
        using namespace core::LocalViewRotate;
        const QByteArray jpeg = withSegment(plainJpeg(), exifSegment(tiffWithMake()));
        const auto info = readJpeg(jpeg);
        QVERIFY(info.hasExif && info.understood);
        QCOMPARE(info.orientationOffset, qint64(-1));
        QCOMPARE(makeOf(jpeg), u"Apple"_s);
        const Plan plan = planJpeg(jpeg, false);
        QVERIFY(plan.ok);
        const QByteArray turned = applied(jpeg, plan);
        const auto after = readJpeg(turned);
        QVERIFY(after.understood);
        QCOMPARE(after.orientation, 8);
        QCOMPARE(after.ifd0Count, 2);
        QCOMPARE(makeOf(turned), u"Apple"_s); // the other tags keep their values
        QCOMPARE(decodedSize(turned), QSize(20, 40));
    }

    void rotateKeepsXmpInStep()
    {
        using namespace core::LocalViewRotate;
        const QByteArray xmp = QByteArray("\xff\xe1\0\0http://ns.adobe.com/xap/1.0/\0", 33) +
                               "<x:xmpmeta><rdf:Description tiff:Orientation=\"1\"/></x:xmpmeta>";
        QByteArray segment = xmp;
        qToBigEndian(quint16(segment.size() - 2), segment.data() + 2);
        const QByteArray once = applied(plainJpeg(), planJpeg(plainJpeg(), true)); // has an orientation tag now
        const QByteArray jpeg = withSegment(once, segment);
        QVERIFY(readJpeg(jpeg).xmpDigitOffset > 0);
        const QByteArray turned = applied(jpeg, planJpeg(jpeg, true));
        QCOMPARE(readJpeg(turned).orientation, 3);
        QVERIFY(turned.contains("tiff:Orientation=\"3\""));
    }

    void rotateRefusesWhatItDoesNotKnow()
    {
        using namespace core::LocalViewRotate;
        QVERIFY(!planJpeg("not a jpeg", true).ok);
        // An orientation of the wrong type is left alone.
        QByteArray tiff("MM\0*\0\0\0\x08", 8);
        QByteArray ifd(2 + 12 + 4, '\0');
        qToBigEndian(quint16(1), ifd.data());
        qToBigEndian(quint16(0x0112), ifd.data() + 2);
        qToBigEndian(quint16(4), ifd.data() + 4); // LONG
        qToBigEndian(quint32(1), ifd.data() + 6);
        const QByteArray jpeg = withSegment(plainJpeg(), exifSegment(tiff + ifd));
        QVERIFY(!readJpeg(jpeg).understood);
        QVERIFY(!planJpeg(jpeg, true).ok);
        // A header cut off before the first scan.
        QVERIFY(!planJpeg(plainJpeg().left(30), true).ok);
    }

    void rotateFiles()
    {
        using namespace core::LocalViewRotate;
        QTemporaryDir dir;
        const QString jpg = dir.filePath(u"photo.jpg"_s);
        writeFile(jpg, plainJpeg());
        QVERIFY(canRotateInPlace(jpg));
        QString error;
        QVERIFY2(rotateInPlace(jpg, true, &error), qPrintable(error)); // inserts Exif
        const qint64 size = QFileInfo(jpg).size();
        QVERIFY2(rotateInPlace(jpg, true, &error), qPrintable(error)); // two bytes in place
        QCOMPARE(QFileInfo(jpg).size(), size);
        QImageReader reader(jpg);
        reader.setAutoTransform(true);
        const QImage image = reader.read();
        QCOMPARE(image.size(), QSize(40, 20));
        // Turned by 180°: the blue column is on the right now.
        QVERIFY(image.pixelColor(38, 10).blue() > 150);
        QVERIFY(image.pixelColor(1, 10).red() > 150);

        // Other formats: a rotated copy.
        const QString png = dir.filePath(u"shot.png"_s);
        QImage source(30, 10, QImage::Format_RGB32);
        source.fill(Qt::green);
        QVERIFY(source.save(png));
        QVERIFY(!canRotateInPlace(png));
        QVERIFY(!rotateInPlace(png, true));
        const QString copy = dir.filePath(u"shot (rotated).jpg"_s);
        QVERIFY2(saveRotatedCopy(png, copy, 1, &error), qPrintable(error));
        QCOMPARE(QImage(copy).size(), QSize(10, 30));
    }

    // MARK: Show in Library

    void libraryPaths()
    {
        using namespace core::LocalViewLibrary;
        QTemporaryDir dir;
        const QString sync = dir.filePath(u"Nextcloud"_s);
        QDir().mkpath(sync + u"/Photos"_s);
        const QString journal = sync + u"/.sync_0123456789ab.db"_s;
        {
            store::Database db(journal);
            db.exec(QString::fromUtf8(fixture("desktop-journal.sql")));
        }
        QList<store::DesktopClient::SyncFolder> folders{{sync + u'/', u"/"_s, journal, {}, false},
                                                        {dir.filePath(u"Work"_s) + u'/', u"/Shared/Work/"_s, {}, {}, false}};
        QCOMPARE(serverPathFor(sync + u"/Photos/IMG_1.jpg"_s, folders), u"/Photos/IMG_1.jpg"_s);
        QCOMPARE(serverPathFor(dir.filePath(u"Work/a b.jpg"_s), folders), u"/Shared/Work/a b.jpg"_s);
        QVERIFY(serverPathFor(dir.filePath(u"Elsewhere/x.jpg"_s), folders).isEmpty());
        QVERIFY(serverPathFor(dir.filePath(u"NextcloudOther/x.jpg"_s), folders).isEmpty()); // a prefix is not a folder
        QCOMPARE(journalFileId(sync + u"/Photos/IMG_1.jpg"_s, folders).value_or(0), FileId(42));
        QCOMPARE(journalFileId(sync + u"/Photos/Big.jpg"_s, folders).value_or(0), FileId(123456789));
        QVERIFY(!journalFileId(sync + u"/Photos/Missing.jpg"_s, folders));
        QVERIFY(!journalFileId(dir.filePath(u"Work/a b.jpg"_s), folders)); // no journal
    }

    void libraryFind()
    {
        using namespace core::LocalViewLibrary;
        QTemporaryDir dir;
        const QString path = dir.filePath(u"library.sqlite"_s);
        {
            store::AccountStore store(path);
            store.migrate();
            auto archived = mediaItem(50, u"/Photos/Archived.jpg"_s, 500);
            archived.isArchived = true;
            auto motion = mediaItem(60, u"/Photos/IMG_0101.MOV"_s, 600);
            motion.isLivePhotoVideo = true;
            store.upsert({mediaItem(42, u"/Photos/IMG_1.jpg"_s, 5), mediaItem(43, u"/Photos/Copy of IMG_1.jpg"_s, 5),
                          mediaItem(70, u"/InstantUpload/IMG_20260101.jpg"_s, 1234, 1'767'225'600), archived, motion});
        }
        // The journal's id wins when the index has it.
        auto result = find(path, {u"/Photos/IMG_1.jpg"_s, u"IMG_1.jpg"_s, 5, {}}, FileId(43));
        QCOMPARE(result.fileId, FileId(43));
        QCOMPARE(result.match, Match::Journal);
        // A journal id the index does not have: the path.
        result = find(path, {u"/Photos/IMG_1.jpg"_s, u"IMG_1.jpg"_s, 5, {}}, FileId(999));
        QCOMPARE(result.fileId, FileId(42));
        QCOMPARE(matchName(result.match), u"path"_s);
        // Outside a sync folder: name and size (case-insensitive).
        result = find(path, {{}, u"img_1.JPG"_s, 5, {}});
        QCOMPARE(result.fileId, FileId(42));
        QCOMPARE(result.match, Match::NameAndSize);
        // Renamed by the upload: size and capture time (within a second).
        result = find(path, {{}, u"DSC_9.jpg"_s, 1234, 1'767'225'600.6});
        QCOMPARE(result.fileId, FileId(70));
        QCOMPARE(result.match, Match::SizeAndTime);
        // Archived photos and Live Photo motion are not in the Library.
        QCOMPARE(find(path, {u"/Photos/Archived.jpg"_s, u"Archived.jpg"_s, 500, {}}).fileId, FileId(0));
        QCOMPARE(find(path, {{}, u"IMG_0101.MOV"_s, 600, {}}).fileId, FileId(0));
        QCOMPARE(find(path, {{}, u"IMG_1.jpg"_s, 6, {}}).fileId, FileId(0));
        QCOMPARE(find(dir.filePath(u"missing.sqlite"_s), {{}, u"IMG_1.jpg"_s, 5, {}}).fileId, FileId(0));
    }
};

QTEST_MAIN(TestWinShell)
#include "test_winshell.moc"
