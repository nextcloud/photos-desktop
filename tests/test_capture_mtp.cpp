// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// capture: cameras and phones over MTP/PTP (SPEC §7.18). Without a device the libgphoto2 backend is tested against
// gphoto2's "Directory Browse" virtual camera (a folder as a camera, `NCP_GPHOTO2_DIRECTORY`).

#include "backup/BackupEngine.h"
#include "backup/MtpBackend.h"
#include "store/AccountStore.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

namespace {
/// A device whose file names are whatever a test says; `download` writes a few bytes to the path it is given.
class FakeMtp : public backup::MtpBackend
{
public:
    QStringList written;
    /// Called with the cancel flag at the start of every download.
    std::function<void(const std::atomic<bool> *)> onDownload;
    QString name() const override { return u"fake"_s; }
    std::vector<backup::MtpDevice> devices() override { return {}; }
    std::vector<backup::MtpFile> list(const backup::MtpDevice &, const std::atomic<bool> *) override { return {}; }
    bool download(const backup::MtpDevice &, const backup::MtpFile &file, const QString &localPath,
                  const std::atomic<bool> *cancel) override
    {
        if (onDownload)
            onDownload(cancel);
        if (cancel && cancel->load())
            return false;
        QFile out(localPath);
        if (!out.open(QIODevice::WriteOnly))
            return false;
        out.write(file.path.toUtf8());
        written.append(localPath);
        return true;
    }
    QImage thumbnail(const backup::MtpDevice &, const backup::MtpFile &, int) override { return {}; }
};
} // namespace

class TestCaptureMtp : public QObject
{
    Q_OBJECT

    QTemporaryDir m_camera;
    QTemporaryDir m_staging;
    QByteArray m_jpeg;

    void put(const QString &relative, const QByteArray &data, qint64 mtime)
    {
        const QString path = m_camera.filePath(relative);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(data);
        file.flush();
        QVERIFY(file.setFileTime(QDateTime::fromSecsSinceEpoch(mtime, QTimeZone::UTC), QFileDevice::FileModificationTime));
    }

private Q_SLOTS:
    void initTestCase()
    {
        QImage image(320, 200, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        QByteArray jpeg;
        {
            QBuffer buffer(&jpeg);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "JPG");
        }
        m_jpeg = jpeg;
        put(u"DCIM/100TEST/IMG_0001.JPG"_s, m_jpeg, 1'750'000'000);
        put(u"DCIM/100TEST/MOV_0002.MOV"_s, QByteArray(5000, 'm'), 1'750'000'100);
        put(u"DCIM/100TEST/notes.txt"_s, "not a photo", 1'750'000'200);
        put(u"DCIM/.thumbnails/IMG_0001.JPG"_s, m_jpeg, 1'750'000'300);
        qputenv("NCP_GPHOTO2_DIRECTORY", m_camera.path().toUtf8());
    }

    void stagingPaths()
    {
        using backup::MtpBackend;
        QCOMPARE(MtpBackend::stagingPath(u"/cache/mtp"_s, u"device:mtp-abc"_s, u"DCIM/100/IMG.JPG"_s),
                 u"/cache/mtp/device_mtp-abc/DCIM/100/IMG.JPG"_s);
        QCOMPARE(MtpBackend::stagingPath(u"/cache/mtp"_s, u"device:mtp-abc"_s, u"../DCIM/100/IMG.JPG"_s),
                 u"/cache/mtp/device_mtp-abc/__/DCIM/100/IMG.JPG"_s);
        QCOMPARE(MtpBackend::stagingPath(u"/cache/mtp"_s, u"device:mtp-abc"_s, {}), u"/cache/mtp/device_mtp-abc"_s);
        QVERIFY(backup::MtpBackend::deviceId(u"Canon"_s, u"123"_s).startsWith(u"device:mtp-"_s));
        QCOMPARE(backup::MtpBackend::deviceId(u"Canon"_s, u"123"_s), backup::MtpBackend::deviceId(u"Canon"_s, u"123"_s));
    }

    void safeNames()
    {
        using backup::MtpBackend;
        QCOMPARE(MtpBackend::safeName(u"IMG_0001.JPG"_s), u"IMG_0001.JPG"_s);
        QCOMPARE(MtpBackend::safeName(u".."_s), u"__"_s);
        QCOMPARE(MtpBackend::safeName(u"."_s), u"_"_s);
        QCOMPARE(MtpBackend::safeName(QString()), u"_"_s);
        QCOMPARE(MtpBackend::safeName(u"a/b\\c:d"_s), u"a_b_c_d"_s);
        QCOMPARE(MtpBackend::safeName(u"a*b?c\"d<e>f|g"_s), u"a_b_c_d_e_f_g"_s);
        QCOMPARE(MtpBackend::safeName(u"nul"_s + QChar(0) + u"x\ty"_s), u"nul_x_y"_s);
        QCOMPARE(MtpBackend::safeName(u"IMG. "_s), u"IMG__"_s);
        QCOMPARE(MtpBackend::safeName(u"CON"_s), u"_CON"_s);
        QCOMPARE(MtpBackend::safeName(u"nul.jpg"_s), u"_nul.jpg"_s);
        QCOMPARE(MtpBackend::safeName(u"com1.JPG"_s), u"_com1.JPG"_s);
        QCOMPARE(MtpBackend::safeName(u"CONTACT.JPG"_s), u"CONTACT.JPG"_s);
        QCOMPARE(MtpBackend::safeRelativePath(u"/DCIM//../100APPLE/IMG.HEIC"_s), u"DCIM/__/100APPLE/IMG.HEIC"_s);
        QCOMPARE(MtpBackend::safeRelativePath(u"//"_s), QString());
    }

    void insideTheStagingFolder()
    {
        using backup::MtpBackend;
        QTemporaryDir dir;
        const QString root = dir.filePath(u"staging"_s);
        QVERIFY(QDir().mkpath(root));
        QVERIFY(MtpBackend::isInside(root, root + u"/DCIM/IMG.JPG"_s));
        QVERIFY(!MtpBackend::isInside(root, root));
        QVERIFY(!MtpBackend::isInside(root, root + u"/../IMG.JPG"_s));
        QVERIFY(!MtpBackend::isInside(root, dir.filePath(u"staging2/IMG.JPG"_s)));
        QVERIFY(!MtpBackend::isInside(root, u"/etc/passwd"_s));
#ifndef Q_OS_WIN
        // A link inside the staging folder that points out of it. (On Windows QFile::link makes a .lnk shortcut,
        // which paths do not pass through: there the file would be inside.)
        QVERIFY(QDir().mkpath(dir.filePath(u"outside"_s)));
        QVERIFY(QFile::link(dir.filePath(u"outside"_s), root + u"/DCIM"_s));
        QVERIFY(!MtpBackend::isInside(root, root + u"/DCIM/IMG.JPG"_s));
#endif
        QVERIFY(!MtpBackend::isInside(dir.filePath(u"missing"_s), dir.filePath(u"missing/IMG.JPG"_s)));
    }

    void importStagesOnlyBelowTheRoot()
    {
        // Device names with `..` and separators are staged below the staging folder, nowhere else.
        QTemporaryDir dir;
        const QString database = dir.filePath(u"library.sqlite"_s);
        {
            store::AccountStore store(database);
            store.migrate();
        }
        FakeMtp fake;
        backup::MtpBackend::setInstance(&fake);
        // A server that refuses everything: the batch stops at the reconciliation, after staging.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (QTcpSocket *socket = server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                    socket->readAll();
                    socket->write("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                });
            }
        });
        const QUrl url(u"http://127.0.0.1:%1"_s.arg(server.serverPort()));
        backup::BackupEngine engine(database, net::ServerConnection(url, u"a"_s, u"a"_s, u"x"_s), {}, {});
        backup::ImportRequest request;
        request.deviceId = u"device:mtp-test"_s;
        request.root = backup::MtpBackend::stagingPath(dir.filePath(u"staging"_s), request.deviceId, {});
        request.mtpFiles = {{u"DCIM/100/IMG_1.JPG"_s, 10, 1'750'000'000, {}},
                            {u"../../evil.jpg"_s, 10, 1'750'000'000, {}},
                            {u"DCIM/a:b.jpg"_s, 10, 1'750'000'000, {}},
                            {u"DCIM/a_b.jpg"_s, 10, 1'750'000'000, {}},
                            {u"DCIM/A_B.jpg"_s, 10, 1'750'000'000, {}}};
        QSignalSpy finished(&engine, &backup::BackupEngine::importFinished);
        engine.importFiles(request);
        backup::MtpBackend::setInstance(nullptr);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(fake.written.size(), 5);
        const QString root = QFileInfo(request.root).absoluteFilePath();
        for (const auto &path : fake.written)
            QVERIFY2(QDir::cleanPath(path).startsWith(root + u'/'), qPrintable(path));
        QSet<QString> distinct; // no file staged over another, also on a case-insensitive disk
        for (const auto &path : fake.written)
            distinct.insert(path.toLower());
        QCOMPARE(distinct.size(), 5);
        QVERIFY(!QFileInfo::exists(dir.filePath(u"evil.jpg"_s)));
        QVERIFY(!QFileInfo::exists(request.root)); // the staging folder is gone afterwards
    }

    void importStopsWhenCancelled()
    {
        // The device transfer gets the engine's cancel flag; after a cancel no further file is copied.
        QTemporaryDir dir;
        const QString database = dir.filePath(u"library.sqlite"_s);
        {
            store::AccountStore store(database);
            store.migrate();
        }
        FakeMtp fake;
        backup::MtpBackend::setInstance(&fake);
        backup::BackupEngine engine(
            database, net::ServerConnection(QUrl(u"http://127.0.0.1:1"_s), u"a"_s, u"a"_s, u"x"_s), {}, {});
        int calls = 0;
        fake.onDownload = [&](const std::atomic<bool> *cancel) {
            QVERIFY(cancel);
            if (++calls == 1)
                engine.cancel(); // from another thread in the app: the user stops the import
        };
        backup::ImportRequest request;
        request.deviceId = u"device:mtp-test"_s;
        request.root = backup::MtpBackend::stagingPath(dir.filePath(u"staging"_s), request.deviceId, {});
        for (int i = 0; i < 5; ++i)
            request.mtpFiles.push_back({u"DCIM/IMG_%1.JPG"_s.arg(i), 10, 1'750'000'000, {}});
        QSignalSpy finished(&engine, &backup::BackupEngine::importFinished);
        engine.importFiles(request);
        backup::MtpBackend::setInstance(nullptr);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(calls, 1);
        QVERIFY(fake.written.isEmpty());
        QVERIFY(!QFileInfo::exists(request.root));
    }

    void directoryBrowseCamera()
    {
#ifndef NCP_HAVE_GPHOTO2
        QSKIP("built without libgphoto2");
#else
        auto *backend = backup::MtpBackend::instance();
        QVERIFY(backend);
        const auto devices = backend->devices();
        const auto it = std::find_if(devices.begin(), devices.end(),
                                     [&](const auto &d) { return d.port == u"disk:"_s + m_camera.path(); });
        QVERIFY2(it != devices.end(), "the Directory Browse camera is listed");
        const backup::MtpDevice device = *it;
        QCOMPARE(device.label, QFileInfo(m_camera.path()).fileName());

        auto files = backend->list(device);
        std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.path < b.path; });
        QCOMPARE(files.size(), size_t(2)); // no text file, nothing from the hidden folder
        QCOMPARE(files[0].path, u"DCIM/100TEST/IMG_0001.JPG"_s);
        QCOMPARE(files[0].size, m_jpeg.size());
        QCOMPARE(qint64(files[0].mtime), 1'750'000'000);
        QCOMPARE(files[1].path, u"DCIM/100TEST/MOV_0002.MOV"_s);
        QCOMPARE(files[1].size, 5000);

        const QString staged = backup::MtpBackend::stagingPath(m_staging.path(), device.id, files[0].path);
        QDir().mkpath(QFileInfo(staged).absolutePath());
        const std::atomic<bool> stop{true};
        QVERIFY(!backend->download(device, files[0], staged, &stop)); // cancelled: nothing left behind
        QVERIFY(!QFileInfo::exists(staged));
        QVERIFY(!QFileInfo::exists(staged + u".part"_s));
        const std::atomic<bool> go{false};
        QVERIFY(backend->download(device, files[0], staged, &go));
        QFile copy(staged);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), m_jpeg);
        QCOMPARE(QFileInfo(staged).lastModified(QTimeZone::UTC).toSecsSinceEpoch(), 1'750'000'000);
        QVERIFY(!QFileInfo::exists(staged + u".part"_s));

        const QImage thumb = backend->thumbnail(device, files[0], 64);
        QVERIFY(!thumb.isNull());
        QVERIFY(std::max(thumb.width(), thumb.height()) <= 64);
        backend->reset();
#endif
    }
};

QTEST_GUILESS_MAIN(TestCaptureMtp)
#include "test_capture_mtp.moc"
