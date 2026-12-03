// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "media/Decoders.h"
#include "media/ImagePipeline.h"
#include "media/PreviewStorage.h"
#include "media/VideoStream.h"
#include "store/AccountStore.h"

#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QSignalSpy>
#include <QtConcurrent/QtConcurrentRun>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <atomic>

using namespace ncp::media;
using namespace Qt::StringLiterals;

namespace {
/// Answers every request with an endless body (no Content-Length, closed at the end): a server that never says how
/// large a file is. Counts what it got out before the client hung up.
class EndlessServer : public QObject
{
public:
    EndlessServer()
    {
        m_thread.start();
        moveToThread(&m_thread);
        QMetaObject::invokeMethod(this, [this] { listen(); }, Qt::BlockingQueuedConnection);
    }
    ~EndlessServer() override
    {
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_server->close();
                delete m_server;
            },
            Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }
    QUrl url() const { return QUrl(u"http://127.0.0.1:%1/"_s.arg(m_port)); }
    static constexpr qint64 total = qint64(400) << 20;
    std::atomic<qint64> sent = 0;
    std::atomic<bool> hungUp = false;

private:
    void listen()
    {
        m_server = new QTcpServer;
        m_server->listen(QHostAddress::LocalHost);
        m_port = m_server->serverPort();
        connect(m_server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = m_server->nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    if (!socket->readAll().contains("\r\n\r\n") || socket->property("answered").toBool())
                        return;
                    socket->setProperty("answered", true);
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nConnection: close\r\n\r\n");
                    more(socket);
                });
                connect(socket, &QTcpSocket::bytesWritten, this, [this, socket] { more(socket); });
                connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                    hungUp = true;
                    socket->deleteLater();
                });
            }
        });
    }
    void more(QTcpSocket *socket)
    {
        static const QByteArray chunk(1 << 20, 'j');
        while (socket->state() == QAbstractSocket::ConnectedState && socket->bytesToWrite() < (4 << 20) &&
               sent < total) {
            socket->write(chunk);
            sent += chunk.size();
        }
        if (sent >= total && socket->bytesToWrite() == 0)
            socket->disconnectFromHost();
    }

    QThread m_thread;
    QTcpServer *m_server = nullptr;
    quint16 m_port = 0;
};
} // namespace

class TestMedia : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void heifKeepsItsColourSpaceAndHonoursTheAllocationLimit()
    {
#ifndef NCP_HAVE_LIBHEIF
        QSKIP("built without libheif");
#else
        // 1024 × 512, Display P3 in an nclx box (heif-enc --colour_primaries 12 --transfer_characteristic 13).
        QFile file(QFINDTESTDATA("fixtures/heif-p3-1024x512.heic"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray data = file.readAll();
        const QImage image = decodeData(data, 0, u"image/heic"_s);
        QCOMPARE(image.size(), QSize(1024, 512));
        QVERIFY(image.colorSpace().isValid());
        QCOMPARE(image.colorSpace().primaries(), QColorSpace::Primaries::DciP3D65);
        QCOMPARE(image.colorSpace().transferFunction(), QColorSpace::TransferFunction::SRgb);

        // libheif decodes at full size, bypassing QImageReader: the same limit applies before anything is allocated.
        QVERIFY(fitsAllocationLimit(QSize(8000, 8000)));
        QVERIFY(!fitsAllocationLimit(QSize(100000, 100000)));
        QVERIFY(!fitsAllocationLimit(QSize(0, 10)));
        const int saved = QImageReader::allocationLimit();
        QImageReader::setAllocationLimit(1); // MB: 1024 × 512 × 4 bytes is 2 MB
        const QImage refused = decodeData(data, 0, u"image/heic"_s);
        QImageReader::setAllocationLimit(saved);
        QVERIFY(refused.isNull());
#endif
    }

    void pipelineGoesWithDecodesInFlight()
    {
        // Many local pictures decoding when the pipeline is destroyed: the decoding threads must not call back into
        // the worker after it is gone.
        QTemporaryDir dir;
        QImage picture(2400, 1600, QImage::Format_RGB32);
        picture.fill(Qt::darkCyan);
        const QString file = dir.filePath(u"photo.jpg"_s);
        QVERIFY(picture.save(file, "JPEG"));
        for (int round = 0; round < 3; ++round) {
            auto pipeline = std::make_unique<ImagePipeline>(dir.filePath(u"cache"_s), ncp::net::ServerConnection());
            for (int i = 1; i <= 40; ++i) {
                ImageKey key;
                key.fileId = -(round * 100 + i);
                key.path = file;
                key.bucket = 1024;
                pipeline->request(key);
            }
            QTest::qWait(5);
            pipeline.reset();
            QTest::qWait(50);
        }
        QVERIFY(true);
    }

    void originalWithoutLengthStopsAtTheCap()
    {
        // No preview on the server, so the original is fetched for a thumbnail; it never says how large it is.
        EndlessServer server;
        QTemporaryDir dir;
        ImagePipeline pipeline(dir.filePath(u"cache"_s),
                               ncp::net::ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"pw"_s));
        QSignalSpy failed(&pipeline, &ImagePipeline::failed);
        ImageKey key;
        key.fileId = 77;
        key.etag = u"e1"_s;
        key.path = u"/huge.jpg"_s;
        key.mimeType = u"image/jpeg"_s;
        key.hasPreview = false;
        pipeline.request(key);
        QTRY_VERIFY_WITH_TIMEOUT(failed.count() == 1, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hungUp.load(), 10000);
        // Stopped soon after the cap, not at the end of the file; nothing kept as the original.
        QVERIFY2(server.sent.load() < maxThumbnailOriginalBytes * 2,
                 QByteArray::number(server.sent.load()).constData());
        QVERIFY(!QFileInfo::exists(CachePaths::original(dir.filePath(u"cache"_s), key.fileId, key.etag, key.path)));
    }

    void rangeHeader()
    {
        QCOMPARE(RangePlan::rangeHeader(0, 1), QByteArray("bytes=0-0"));
        QCOMPARE(RangePlan::rangeHeader(1048576, 1048576), QByteArray("bytes=1048576-2097151"));
        QCOMPARE(RangePlan::rangeHeader(10, 0), QByteArray("bytes=10-10"));
    }

    void totalLength()
    {
        QCOMPARE(RangePlan::totalLength("bytes 0-1/12345"), std::optional<qint64>(12345));
        QCOMPARE(RangePlan::totalLength("bytes 0-1/*"), std::nullopt);
        QCOMPARE(RangePlan::totalLength("garbage"), std::nullopt);
        QCOMPARE(RangePlan::blockCount(0), 0);
        QCOMPARE(RangePlan::blockCount(1), 1);
        QCOMPARE(RangePlan::blockCount(RangePlan::blockSize), 1);
        QCOMPARE(RangePlan::blockCount(RangePlan::blockSize + 1), 2);
    }

    void nextFetch()
    {
        // A waiting reader gets its block alone, at once.
        auto f = RangePlan::next(7, 7, 30, {}, {});
        QCOMPARE(f.firstBlock, 7);
        QCOMPARE(f.count, 1);
        // Otherwise the read-ahead window behind the head, up to four blocks per request.
        f = RangePlan::next(-1, 0, 30, {}, {});
        QCOMPARE(f.firstBlock, 0);
        QCOMPARE(f.count, RangePlan::maxRunBlocks);
        f = RangePlan::next(-1, 0, 30, {0, 1}, {2});
        QCOMPARE(f.firstBlock, 3);
        QCOMPARE(f.count, 4); // a run starts in the window [0, 4] and goes on, so requests stay 4 MiB
        // A demand block that is already on its way is not fetched twice.
        f = RangePlan::next(2, 2, 30, {}, {2});
        QCOMPARE(f.firstBlock, 3);
        // Nothing to do when the window is complete; nothing past the end.
        QVERIFY(!RangePlan::next(-1, 0, 30, {0, 1, 2, 3, 4}, {}).isValid());
        f = RangePlan::next(-1, 28, 30, {}, {});
        QCOMPARE(f.firstBlock, 28);
        QCOMPARE(f.count, 2);
        QVERIFY(!RangePlan::next(40, 40, 30, {}, {}).isValid());
    }

    void evictions()
    {
        QList<qint64> lru;
        for (qint64 i = 0; i < RangePlan::cacheBlocks; ++i)
            lru.append(i);
        QVERIFY(RangePlan::evictions(lru, 0).isEmpty());
        lru.append(100);
        lru.append(101);
        // Least recently used first, but never the window at the head (blocks 0…4 here).
        QCOMPARE(RangePlan::evictions(lru, 0), (QList<qint64>{5, 6}));
        QCOMPARE(RangePlan::evictions(lru, 50), (QList<qint64>{0, 1}));
    }

    void webpStorage()
    {
        if (!PreviewStorage::canEncodeWebP())
            QSKIP("Qt's WebP image plugin is not installed");
        QImage image(256, 192, QImage::Format_RGB32);
        QPainter painter(&image);
        QLinearGradient gradient(0, 0, 256, 192);
        gradient.setColorAt(0, Qt::red);
        gradient.setColorAt(1, Qt::blue);
        painter.fillRect(image.rect(), gradient);
        painter.end();
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "JPEG", 95);
        const QByteArray stored = PreviewStorage::encodeForDisk(jpeg);
        QVERIFY(stored.startsWith("RIFF"));
        QVERIFY(stored.size() < jpeg.size());
        const QImage back = QImage::fromData(stored);
        QCOMPARE(back.size(), image.size());
        // Bytes that are not an image are stored as they came.
        QCOMPARE(PreviewStorage::encodeForDisk("not an image"), QByteArray("not an image"));
    }

    // testdata: HEIC and RAW files without a server preview are named by id in grids; their path comes from the index.
    void pathsFromIndex()
    {
        QTemporaryDir dir;
        const QString database = dir.filePath(u"library.sqlite"_s);
        ncp::store::AccountStore store(database);
        store.migrate();
        ncp::MediaItem heic;
        heic.fileId = 7289;
        heic.path = u"/Photos/Test data/Live Photos/IMG_0101.HEIC"_s;
        heic.name = u"IMG_0101.HEIC"_s;
        heic.mimeType = u"image/heic"_s;
        heic.kind = ncp::MediaKind::Image;
        heic.etag = u"e1"_s;
        heic.modifiedAt = 1000;
        heic.hasPreview = false;
        store.upsert({heic});

        const auto resolve = ImagePipeline::pathsFromIndex(database);
        // The pipeline calls it on its worker thread: a connection of that thread's own.
        QCOMPARE(QtConcurrent::run([resolve] { return resolve(7289); }).result(), heic.path);
        QCOMPARE(resolve(7289), heic.path);
        QVERIFY(resolve(1).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestMedia)
#include "test_media.moc"
