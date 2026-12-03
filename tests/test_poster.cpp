// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// media-finish: poster frames of videos (choice of the frame, black frames, stored buckets, byte ranges with a limit).

#include "media/VideoPoster.h"

#include <QFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <atomic>

using namespace Qt::StringLiterals;
using namespace ncp::media;

namespace {

QImage filled(QColor color, QSize size = {64, 48})
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    return image;
}

/// A file server with byte ranges on its own thread (the reader blocks the test's thread).
class RangeServer : public QObject
{
public:
    QByteArray data;
    bool ignoreRanges = false;
    std::atomic<int> requests = 0;
    std::atomic<qint64> sent = 0;

    explicit RangeServer(QByteArray bytes)
        : data(std::move(bytes))
    {
        m_thread.start();
        moveToThread(&m_thread);
        QMetaObject::invokeMethod(this, [this] { listen(); }, Qt::BlockingQueuedConnection);
    }
    ~RangeServer() override
    {
        QMetaObject::invokeMethod(this, [this] { m_server->close(); delete m_server; }, Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }
    QUrl url() const { return QUrl(u"http://127.0.0.1:%1/remote.php/dav/files/alice/clip.mp4"_s.arg(m_port)); }

private:
    void listen()
    {
        m_server = new QTcpServer;
        m_server->listen(QHostAddress::LocalHost);
        m_port = m_server->serverPort();
        connect(m_server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = m_server->nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }

    void read(QTcpSocket *socket)
    {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QByteArray head = buffer.left(end);
        buffer.remove(0, end + 4);
        ++requests;
        QByteArray range;
        for (const QByteArray &line : head.split('\n')) {
            if (line.toLower().startsWith("range:"))
                range = line.mid(6).trimmed();
        }
        QByteArray body = data;
        QByteArray status = "200 OK";
        QByteArray extra;
        if (!range.isEmpty() && !ignoreRanges && range.startsWith("bytes=")) {
            const QList<QByteArray> bounds = range.mid(6).split('-');
            const qint64 first = bounds.value(0).toLongLong();
            const qint64 last = std::min<qint64>(bounds.value(1).toLongLong(), data.size() - 1);
            body = data.mid(first, last - first + 1);
            status = "206 Partial Content";
            extra = "Content-Range: bytes " + QByteArray::number(first) + '-' + QByteArray::number(last) + '/' +
                    QByteArray::number(data.size()) + "\r\n";
        }
        sent += body.size();
        socket->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + extra + "\r\n" + body);
        socket->flush();
    }

    QThread m_thread;
    QTcpServer *m_server = nullptr;
    quint16 m_port = 0;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

QByteArray fixture()
{
    QFile file(QFINDTESTDATA("fixtures/poster-dark-start.mp4"));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

ncp::net::Request requestFor(const QUrl &url)
{
    ncp::net::Request request;
    request.url = url;
    return request;
}

} // namespace

class TestPoster : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void candidateTimes()
    {
        QCOMPARE(VideoPoster::candidateTimes(12), (QList<double>{1, 3, 6}));
        // Apple's choice first (a second in), later ones for a dark start, never closer than a quarter second.
        QCOMPARE(VideoPoster::candidateTimes(3.04), (QList<double>{1, 1.52, 2}));
        const auto shortClip = VideoPoster::candidateTimes(2);
        QCOMPARE(shortClip.size(), 3);
        QVERIFY(qFuzzyCompare(shortClip[0], 2.0 / 3)); // a third of a short clip
        QCOMPARE(VideoPoster::candidateTimes(0), (QList<double>{0}));
        QCOMPARE(VideoPoster::candidateTimes(qQNaN()), (QList<double>{0}));
        // A very short clip: only its third.
        QCOMPARE(VideoPoster::candidateTimes(0.3).size(), 1);
    }

    void blackFrames()
    {
        QVERIFY(VideoPoster::isBlack(QImage()));
        QVERIFY(VideoPoster::isBlack(filled(Qt::black)));
        QVERIFY(VideoPoster::isBlack(filled(QColor(8, 8, 8))));
        // A black frame with a small bright logo is still black.
        QImage logo = filled(Qt::black, {100, 100});
        for (int y = 45; y < 55; ++y)
            for (int x = 45; x < 55; ++x)
                logo.setPixel(x, y, qRgb(255, 255, 255));
        QVERIFY(VideoPoster::isBlack(logo));
        // A dark scene is not.
        QVERIFY(!VideoPoster::isBlack(filled(QColor(40, 30, 50))));
        QVERIFY(!VideoPoster::isBlack(filled(Qt::gray)));
        QVERIFY(qAbs(VideoPoster::meanLuma(filled(Qt::white)) - 1.0) < 0.01);
    }

    void pickSkipsBlackFrames()
    {
        QList<double> asked;
        const auto frames = [&](double time) {
            asked.append(time);
            if (time < 2)
                return filled(Qt::black);
            return filled(Qt::darkCyan);
        };
        const QImage chosen = VideoPoster::pick({1, 1.5, 2, 3}, frames);
        QCOMPARE(chosen.pixel(0, 0), QColor(Qt::darkCyan).rgb());
        QCOMPARE(asked, (QList<double>{1, 1.5, 2})); // stops at the first good frame

        // All dark: the brightest; unreadable times are skipped.
        const QImage dark = VideoPoster::pick({1, 2, 3}, [](double time) {
            if (time == 2)
                return QImage();
            return filled(time == 3 ? QColor(12, 12, 12) : QColor(4, 4, 4));
        });
        QCOMPARE(dark.pixel(0, 0), qRgb(12, 12, 12));

        // Stopped: nothing more is read.
        int reads = 0;
        const QImage none = VideoPoster::pick({1, 2}, [&](double) { ++reads; return filled(Qt::black); }, [&] { return reads > 0; });
        QCOMPARE(reads, 1);
        QVERIFY(!none.isNull()); // the one dark frame read so far
    }

    void storedBuckets()
    {
        QCOMPARE(VideoPoster::renderBucket(64), 1024);
        QCOMPARE(VideoPoster::renderBucket(4096), 4096);
        QCOMPARE(VideoPoster::storedBuckets(1024, 256), (QList<int>{64, 256, 1024}));
        // A small video: what it has, and the bucket asked for.
        QCOMPARE(VideoPoster::storedBuckets(720, 1024), (QList<int>{64, 256, 1024}));
        QCOMPARE(VideoPoster::storedBuckets(1024, 4096), (QList<int>{64, 256, 1024, 4096}));
    }

    void rangeReader()
    {
        QByteArray data(int(VideoPoster::chunkBytes * 3 + 1000), Qt::Uninitialized);
        for (qsizetype i = 0; i < data.size(); ++i)
            data[i] = char(i * 31 % 251);
        RangeServer server(data);
        VideoPoster::RangeReader reader(requestFor(server.url()), -1);
        QCOMPARE(reader.size(), qint64(data.size())); // learnt from Content-Range
        QCOMPARE(reader.read(10, 100), data.mid(10, 100));
        // At most to the end of a chunk; the tail of the file.
        const qint64 tail = data.size() - 500;
        QCOMPARE(reader.read(tail, 4000), data.mid(tail, 500));
        QCOMPARE(reader.read(VideoPoster::chunkBytes - 10, 100), data.mid(VideoPoster::chunkBytes - 10, 10));
        const int before = server.requests;
        QCOMPARE(reader.read(20, 10), data.mid(20, 10)); // kept: no new request
        QCOMPARE(int(server.requests), before);
        QVERIFY(reader.read(data.size(), 10).isEmpty());
        QCOMPARE(reader.failure(), VideoPoster::Failure::None);
        QVERIFY(reader.fetched() < data.size());
    }

    void rangeReaderFromAnotherThread()
    {
        // server-verify: the FFmpeg backend reads from its demuxer thread, whose own timers must not run inside a
        // read (they re-entered the demuxer and crashed it on Linux). The request runs on the reader's worker.
        QByteArray data(int(VideoPoster::chunkBytes * 2), Qt::Uninitialized);
        for (qsizetype i = 0; i < data.size(); ++i)
            data[i] = char(i * 7 % 253);
        RangeServer server(data);
        VideoPoster::RangeReader reader(requestFor(server.url()), -1);
        QByteArray got;
        std::atomic<bool> timerRanDuringRead = false;
        std::atomic<bool> done = false;
        auto *thread = QThread::create([&] {
            QTimer timer;
            timer.setInterval(0);
            bool reading = false;
            QObject::connect(&timer, &QTimer::timeout, [&] {
                if (reading)
                    timerRanDuringRead = true;
            });
            timer.start();
            reading = true;
            got = reader.read(VideoPoster::chunkBytes + 5, 50);
            reading = false;
            done = true;
        });
        thread->start();
        QTRY_VERIFY_WITH_TIMEOUT(done, 10'000);
        thread->wait();
        delete thread;
        QCOMPARE(got, data.mid(VideoPoster::chunkBytes + 5, 50));
        QVERIFY(!timerRanDuringRead);
        QCOMPARE(reader.failure(), VideoPoster::Failure::None);
    }

    void rangeReaderLimit()
    {
        QByteArray data(int(VideoPoster::chunkBytes * 8), 'x');
        RangeServer server(data);
        // Two chunks at most: the third one is not fetched, and the file counts as unreadable (not asked again).
        VideoPoster::RangeReader reader(requestFor(server.url()), data.size(), VideoPoster::chunkBytes * 2);
        QVERIFY(!reader.read(0, 10).isEmpty());
        QVERIFY(!reader.read(VideoPoster::chunkBytes * 5, 10).isEmpty());
        QVERIFY(reader.read(VideoPoster::chunkBytes * 7, 10).isEmpty());
        QVERIFY(reader.limitReached());
        QCOMPARE(reader.failure(), VideoPoster::Failure::Unreadable);
        QVERIFY(server.sent <= VideoPoster::chunkBytes * 2);
    }

    void rangeReaderWithoutRanges()
    {
        // A server that ignores ranges: a small file still works (sliced from the whole body).
        const QByteArray data = "0123456789abcdef";
        RangeServer server(data);
        server.ignoreRanges = true;
        VideoPoster::RangeReader reader(requestFor(server.url()), -1);
        QCOMPARE(reader.size(), qint64(data.size()));
        QCOMPARE(reader.read(4, 6), QByteArray("456789"));

        // A large one is not kept in memory beyond the limit: given up (and not asked again).
        RangeServer large(QByteArray(4 << 20, 'x'));
        large.ignoreRanges = true;
        VideoPoster::RangeReader limited(requestFor(large.url()), -1, 256 << 10);
        QCOMPARE(limited.size(), qint64(-1));
        QCOMPARE(limited.failure(), VideoPoster::Failure::Unreadable);
        QVERIFY(limited.limitReached());
        QVERIFY(limited.read(0, 10).isEmpty());
    }

    void rangeReaderNetworkFailure()
    {
        VideoPoster::RangeReader reader(requestFor(QUrl(u"http://127.0.0.1:9/clip.mp4"_s)), -1);
        QCOMPARE(reader.size(), qint64(-1));
        QCOMPARE(reader.failure(), VideoPoster::Failure::Network); // tried again later, not "unreadable"
    }

    void posterFromFile()
    {
        const QString path = QFINDTESTDATA("fixtures/poster-dark-start.mp4");
        const auto result = VideoPoster::fromFile(path, 1024);
        if (result.image.isNull() && result.failure == VideoPoster::Failure::Unreadable) {
            // win-verify: NCP_REQUIRE_MEDIA_BACKEND=1 (the Windows CI) turns the skip into a failure.
            if (qEnvironmentVariableIntValue("NCP_REQUIRE_MEDIA_BACKEND") == 1)
                QFAIL("This Qt Multimedia backend cannot decode the clip here (no video backend in this environment).");
            QSKIP("This Qt Multimedia backend cannot decode the clip here (no video backend in this environment).");
        }
        QVERIFY2(!result.image.isNull(), qPrintable(result.detail));
        // Black for the first 1.25 s: the poster is a later frame.
        QVERIFY(!VideoPoster::isBlack(result.image));
        QCOMPARE(result.image.size(), QSize(160, 120));
        QCOMPARE(VideoPoster::fromFile(u"/nonexistent/clip.mp4"_s, 256).failure, VideoPoster::Failure::Unreadable);
    }

    void posterFromRanges()
    {
        const QByteArray data = fixture();
        QVERIFY(!data.isEmpty());
        RangeServer server(data);
        VideoPoster::RangeReader reader(requestFor(server.url()), -1);
        const auto result = VideoPoster::fromRemote(reader, u"clip.mp4"_s, 256);
        if (result.image.isNull() && result.failure == VideoPoster::Failure::Unreadable && reader.failure() == VideoPoster::Failure::None) {
            // win-verify: NCP_REQUIRE_MEDIA_BACKEND=1 (the Windows CI) turns the skip into a failure.
            if (qEnvironmentVariableIntValue("NCP_REQUIRE_MEDIA_BACKEND") == 1)
                QFAIL("This Qt Multimedia backend cannot decode the clip here (no video backend in this environment).");
            QSKIP("This Qt Multimedia backend cannot decode the clip here (no video backend in this environment).");
        }
        QVERIFY2(!result.image.isNull(), qPrintable(result.detail));
        QVERIFY(!VideoPoster::isBlack(result.image));
        QVERIFY(result.bytesRead <= data.size());

        // Not a video: unreadable, remembered.
        RangeServer junk(QByteArray(4000, 'j'));
        VideoPoster::RangeReader junkReader(requestFor(junk.url()), -1);
        QCOMPARE(VideoPoster::fromRemote(junkReader, u"junk.mp4"_s, 256).failure, VideoPoster::Failure::Unreadable);
    }
};

QTEST_MAIN(TestPoster)
#include "test_poster.moc"
