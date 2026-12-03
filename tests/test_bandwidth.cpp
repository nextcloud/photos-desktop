// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// media-finish: bandwidth limits (SPEC §7.17.2) — the token bucket, the throttled upload body, uploads through the one
// uploader and file downloads against an in-process server.

#include "net/Bandwidth.h"
#include "net/Client.h"
#include "net/Uploader.h"

#include <QBuffer>
#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace ncp::net;

namespace {

/// Answers PUT with 201 and a file id, GET with `download` bytes. Same thread: the blocking client runs an event loop.
class TinyServer : public QObject
{
public:
    QByteArray download;
    QByteArray received;

    TinyServer()
    {
        m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = m_server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
    QUrl url() const { return QUrl(u"http://127.0.0.1:%1"_s.arg(m_server.serverPort())); }

private:
    void read(QTcpSocket *socket)
    {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        const QByteArray head = buffer.left(end);
        qint64 length = 0;
        for (const QByteArray &line : head.split('\n')) {
            if (line.toLower().startsWith("content-length:"))
                length = line.mid(15).trimmed().toLongLong();
        }
        if (buffer.size() < end + 4 + length)
            return;
        received = buffer.mid(end + 4, length);
        buffer.clear();
        if (head.startsWith("PUT")) {
            socket->write("HTTP/1.1 201 Created\r\nContent-Length: 0\r\nOC-FileId: 00000042ocabc\r\nOC-ETag: \"e1\"\r\n\r\n");
        } else {
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(download.size()) + "\r\n\r\n" + download);
        }
        socket->flush();
    }

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

/// Restores the app-wide limits after a test.
struct LimitGuard
{
    ~LimitGuard()
    {
        Bandwidth::upload().setRate(0);
        Bandwidth::download().setRate(0);
    }
};

} // namespace

class TestBandwidth : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void tokenBucket()
    {
        qint64 now = 1000;
        RateLimiter limiter([&] { return now; });
        // Unlimited: everything at once.
        QVERIFY(!limiter.isLimited());
        QCOMPARE(limiter.grant(10'000'000), qint64(10'000'000));
        QCOMPARE(limiter.waitMs(), qint64(0));

        limiter.setRate(100'000); // 100 KB/s: bursts of a quarter second (25 000 bytes)
        QCOMPARE(limiter.grant(40'000), qint64(25'000));
        QCOMPARE(limiter.grant(1), qint64(0));
        QCOMPARE(limiter.waitMs(), qint64(1)); // one byte comes after 0.01 ms, rounded up
        now += 100; // 10 000 bytes more
        QCOMPARE(limiter.grant(40'000), qint64(10'000));
        // A long pause never saves up more than one burst.
        now += 60'000;
        QCOMPARE(limiter.grant(1'000'000), qint64(25'000));
        // Over a simulated second at most rate + burst go through.
        qint64 total = 0;
        for (int step = 0; step < 100; ++step) {
            now += 10;
            total += limiter.grant(1'000'000);
        }
        QVERIFY(total >= 99'000 && total <= 101'000);

        // Small rates still allow useful pieces (the burst is at least 16 KiB).
        limiter.setRate(1000);
        QCOMPARE(limiter.grant(100'000), RateLimiter::minimumBurst);
        limiter.setRate(0);
        QCOMPARE(limiter.grant(5), qint64(5));
    }

    void acquireWaits()
    {
        RateLimiter limiter;
        limiter.setRate(200'000);
        QElapsedTimer timer;
        timer.start();
        qint64 total = 0;
        while (total < 150'000)
            total += limiter.acquire(150'000 - total);
        // 50 000 bytes of burst, then 100 000 at 200 KB/s: about half a second.
        QVERIFY2(timer.elapsed() >= 400, qPrintable(QString::number(timer.elapsed())));
        QVERIFY2(timer.elapsed() < 2000, qPrintable(QString::number(timer.elapsed())));

        auto cancel = std::make_shared<CancelToken>();
        limiter.setRate(1000);
        limiter.grant(1'000'000);
        cancel->cancel();
        QCOMPARE(limiter.acquire(10'000, cancel), qint64(0));
    }

    void modes()
    {
        using Bandwidth::Mode;
        QCOMPARE(Bandwidth::effectiveRate(Mode::None, 300, true, true), qint64(0));
        QCOMPARE(Bandwidth::effectiveRate(Mode::Limit, 300, false, true), qint64(300'000));
        QCOMPARE(Bandwidth::effectiveRate(Mode::Limit, 0, false, false), qint64(1000)); // never "0 = unlimited" by accident
        // Automatic: only on a metered connection.
        QCOMPARE(Bandwidth::effectiveRate(Mode::Automatic, 300, false, true), qint64(0));
        QCOMPARE(Bandwidth::effectiveRate(Mode::Automatic, 300, true, true), qint64(Bandwidth::automaticUploadKBps) * 1000);
        QCOMPARE(Bandwidth::effectiveRate(Mode::Automatic, 300, true, false), qint64(Bandwidth::automaticDownloadKBps) * 1000);
        for (const Mode mode : {Mode::None, Mode::Automatic, Mode::Limit})
            QVERIFY(Bandwidth::modeFromString(Bandwidth::toString(mode)) == mode);
        QVERIFY(Bandwidth::modeFromString(u"bogus"_s) == Mode::None);
    }

    void throttledDevice()
    {
        QByteArray data(120'000, 'u');
        for (int i = 0; i < data.size(); ++i)
            data[i] = char(i % 253);
        QBuffer source(&data);
        source.open(QIODevice::ReadOnly);
        RateLimiter limiter;
        limiter.setRate(200'000);
        ThrottledDevice device(&source, limiter);
        QVERIFY(device.open(QIODevice::ReadOnly));
        QCOMPARE(device.size(), qint64(data.size()));
        QElapsedTimer timer;
        timer.start();
        QByteArray read;
        while (!device.atEnd())
            read += device.read(64 * 1024);
        QCOMPARE(read, data);
        QVERIFY2(timer.elapsed() >= 250, qPrintable(QString::number(timer.elapsed()))); // (120 000 − 50 000) / 200 000 s
        QVERIFY(device.seek(1000));
        QCOMPARE(device.read(10), data.mid(1000, 10));
    }

    void uploadKeepsTheLimit()
    {
        LimitGuard guard;
        TinyServer server;
        QTemporaryDir dir;
        const QString path = dir.filePath(u"photo.jpg"_s);
        QByteArray data(300'000, 'p');
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(data);
        }
        Uploader uploader(ServerConnection(server.url(), u"alice"_s, u"alice"_s, u"secret"_s));
        uploader.checksum = false;

        QElapsedTimer timer;
        timer.start();
        uploader.uploadTo(path, u"/Photos/photo.jpg"_s, {});
        const qint64 unlimited = timer.elapsed();
        QCOMPARE(server.received.size(), data.size());

        Bandwidth::upload().setRate(400'000); // 400 KB/s: (300 000 − 100 000 burst) / 400 000 = 0.5 s at least
        timer.restart();
        const auto uploaded = uploader.uploadTo(path, u"/Photos/photo2.jpg"_s, {});
        const qint64 limited = timer.elapsed();
        QCOMPARE(uploaded.fileId, ncp::FileId(42));
        QCOMPARE(server.received, data);
        QVERIFY2(limited >= 450, qPrintable(u"limited %1 ms, unlimited %2 ms"_s.arg(limited).arg(unlimited)));
        QVERIFY2(limited < 5000, qPrintable(QString::number(limited)));
    }

    void downloadKeepsTheLimit()
    {
        LimitGuard guard;
        TinyServer server;
        server.download = QByteArray(4'000'000, 'd');
        QTemporaryDir dir;
        Request request;
        request.url = server.url();
        request.downloadTo = dir.filePath(u"original.mov"_s);

        // 2 MB/s: (4 000 000 − 500 000 burst) / 2 000 000 = 1.75 s; the socket's own buffers (data that arrived before it
        // was read) take some of it off on a local connection, so at least a second.
        Bandwidth::download().setRate(2'000'000);
        QElapsedTimer timer;
        timer.start();
        const auto response = HttpClient::forCurrentThread().send(request);
        const qint64 limited = timer.elapsed();
        QVERIFY(response.isSuccess());
        QFile file(request.downloadTo);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.size(), qint64(server.download.size()));
        QVERIFY2(limited >= 1000, qPrintable(QString::number(limited)));

        // Previews and other requests into memory are never limited.
        Request preview;
        preview.url = server.url();
        timer.restart();
        QCOMPARE(HttpClient::forCurrentThread().send(preview).data.size(), server.download.size());
        QVERIFY2(timer.elapsed() < 700, qPrintable(QString::number(timer.elapsed())));
    }
};

QTEST_GUILESS_MAIN(TestBandwidth)
#include "test_bandwidth.moc"
