// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The blocking HTTP client against a scripted local server (TinyHttpServer.h): quitting ends every request a worker
// thread waits for (a server that never answers, a long job of many requests, the wait between retries), and the
// client's own retries wait as long as the server asks with `Retry-After`, up to a limit.

#include "net/Http.h"
#include "TinyHttpServer.h"

#include <QElapsedTimer>
#include <QFile>
#include <QtConcurrent/QtConcurrentRun>
#include <QTemporaryDir>
#include <QTest>
#include <QThreadPool>

#include <atomic>

using namespace ncp;
using namespace Qt::StringLiterals;
using net::HttpClient;
using net::NetworkError;
using test::TinyHttpServer;

namespace {
/// Generous: a worker that is not ended would wait for the request's own time limit (minutes).
constexpr int promptly = 30'000;

struct Result
{
    int status = 0;
    std::optional<NetworkError::Kind> error;
    int retryAfter = 0;
};

Result sendAndCheck(const net::Request &request, const net::CancelTokenPtr &cancel = {})
{
    Result result;
    try {
        const auto response = HttpClient::forCurrentThread().send(request, cancel);
        result.status = response.status;
        HttpClient::throwIfError(response);
    } catch (const NetworkError &error) {
        result.error = error.kind();
        result.retryAfter = error.retryAfter;
    }
    return result;
}
} // namespace

class TestHttp : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void cleanup() { HttpClient::resetShutdown(); }

    void aRequestNobodyAnswersEndsWhenTheAppQuits()
    {
        // As the notifications list or a label sync on a thread of the global pool: no cancel token, a server that
        // took the request and never answers. The application object waits for the pool when it is destroyed.
        TinyHttpServer server;
        server.handler = [](const TinyHttpServer::Seen &) { return std::nullopt; };
        net::Request request;
        request.url = server.url(u"/hangs"_s);
        request.timeoutMs = 600'000;
        auto future = QtConcurrent::run([request] { return sendAndCheck(request); });
        QTRY_COMPARE(server.count("/hangs"), 1);
        QVERIFY(!future.isFinished());
        QVERIFY(!HttpClient::isShuttingDown());
        HttpClient::beginShutdown();
        QVERIFY(HttpClient::isShuttingDown());
        QVERIFY(QThreadPool::globalInstance()->waitForDone(promptly));
        QCOMPARE(future.result().error, NetworkError::Kind::Cancelled);
    }

    void aJobOfManyRequestsEndsWhenTheAppQuits()
    {
        // What kept the app from quitting for minutes: a label sync asks for one person after the other, and every
        // request is answered. The next one after the quit ends the job.
        TinyHttpServer server;
        const QUrl url = server.url(u"/person"_s);
        std::atomic<int> sent{0};
        auto future = QtConcurrent::run([url, &sent] {
            for (int i = 0; i < 1'000'000; ++i) {
                net::Request request;
                request.url = url;
                const auto result = sendAndCheck(request);
                if (result.error)
                    return *result.error;
                ++sent;
            }
            return NetworkError::Kind::Http;
        });
        QTRY_VERIFY(sent.load() >= 3);
        HttpClient::beginShutdown();
        QVERIFY(QThreadPool::globalInstance()->waitForDone(promptly));
        QCOMPARE(future.result(), NetworkError::Kind::Cancelled);
        QVERIFY(sent.load() < 1'000'000);
    }

    void theWaitBetweenRetriesEndsWhenTheAppQuits()
    {
        TinyHttpServer server;
        server.handler = [](const TinyHttpServer::Seen &) {
            return TinyHttpServer::Answer{503, {}, {{"Retry-After", "15"}}};
        };
        net::Request request;
        request.url = server.url(u"/busy"_s);
        request.retry = true;
        auto future = QtConcurrent::run([request] { return sendAndCheck(request); });
        QTRY_COMPARE(server.count("/busy"), 1);
        QTest::qWait(300); // in the wait before the second attempt
        QVERIFY(!future.isFinished());
        HttpClient::beginShutdown();
        QVERIFY(QThreadPool::globalInstance()->waitForDone(promptly));
        QCOMPARE(future.result().error, NetworkError::Kind::Cancelled);
        QCOMPARE(server.count("/busy"), 1);
    }

    void aRequestThatBelongsToQuittingIsStillSent()
    {
        // The "Add from Phone" link is taken back while the app quits: its token says so, and its owner bounds it.
        TinyHttpServer server;
        HttpClient::beginShutdown();
        net::Request request;
        request.url = server.url(u"/revoke"_s);
        QCOMPARE(sendAndCheck(request).error, NetworkError::Kind::Cancelled);
        QCOMPARE(sendAndCheck(request, std::make_shared<net::CancelToken>()).error, NetworkError::Kind::Cancelled);
        QCOMPARE(server.count(), 0);
        auto token = std::make_shared<net::CancelToken>();
        token->setOutlivesShutdown(true);
        const auto result = sendAndCheck(request, token);
        QVERIFY(!result.error);
        QCOMPARE(result.status, 200);
        QCOMPARE(server.count("/revoke"), 1);
        // Its own cancel still ends it.
        token->cancel();
        QCOMPARE(sendAndCheck(request, token).error, NetworkError::Kind::Cancelled);
    }

    void aDownloadThatCannotBeWrittenIsALocalFailure()
    {
        // The destination is below a file: nothing can be created there. That was reported as a connection failure
        // and, being one, sent again three times.
        TinyHttpServer server;
        server.handler = [](const TinyHttpServer::Seen &) { return TinyHttpServer::Answer{200, "picture", {}}; };
        QTemporaryDir dir;
        QFile blocker(dir.filePath(u"not-a-folder"_s));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        net::Request request;
        request.url = server.url(u"/original"_s);
        request.retry = true;
        request.downloadTo = dir.filePath(u"not-a-folder/photo.jpg"_s);
        try {
            HttpClient::forCurrentThread().send(request);
            QFAIL("no error");
        } catch (const NetworkError &error) {
            QCOMPARE(error.kind(), NetworkError::Kind::LocalFile);
            QVERIFY(!error.isTransient());
            QVERIFY(!error.description().isEmpty());
        }
        QVERIFY(server.count("/original") <= 1);
    }

    void retriesWaitAsLongAsTheServerAsks()
    {
        // 503 with `Retry-After: 3`, then 200: the second attempt comes after three seconds, not after the client's
        // own first back-off of one.
        TinyHttpServer server;
        server.handler = [&server](const TinyHttpServer::Seen &) {
            if (server.requests.size() == 1)
                return TinyHttpServer::Answer{503, {}, {{"Retry-After", "3"}}};
            return TinyHttpServer::Answer{200, "ok", {}};
        };
        net::Request request;
        request.url = server.url(u"/later"_s);
        request.retry = true;
        const auto response = HttpClient::forCurrentThread().send(request);
        QCOMPARE(response.status, 200);
        QCOMPARE(response.data, QByteArray("ok"));
        QCOMPARE(server.requests.size(), 2);
        // A lower bound only, with some room for the clocks of the two ends.
        QVERIFY2(server.requests[1].at - server.requests[0].at >= 2800,
                 qPrintable(QString::number(server.requests[1].at - server.requests[0].at)));
    }

    void retriesWithoutRetryAfterKeepTheirBackOff()
    {
        TinyHttpServer server;
        server.handler = [&server](const TinyHttpServer::Seen &) {
            return TinyHttpServer::Answer{server.requests.size() < 3 ? 502 : 200, {}, {}};
        };
        net::Request request;
        request.url = server.url(u"/flaky"_s);
        request.retry = true;
        QCOMPARE(HttpClient::forCurrentThread().send(request).status, 200);
        QCOMPARE(server.requests.size(), 3);
        QVERIFY(server.requests[1].at - server.requests[0].at >= 800);
        QVERIFY(server.requests[2].at - server.requests[1].at >= 1700);
    }

    void aLongRetryAfterGoesToTheCaller()
    {
        // Two minutes: the caller is not kept waiting and the server is not asked again before its time. The error
        // carries what the server asked for.
        TinyHttpServer server;
        server.handler = [](const TinyHttpServer::Seen &) {
            return TinyHttpServer::Answer{429, {}, {{"Retry-After", "120"}}};
        };
        QVERIFY(120 > HttpClient::maxRetryAfterWait);
        net::Request request;
        request.url = server.url(u"/limited"_s);
        request.retry = true;
        const auto result = sendAndCheck(request);
        QCOMPARE(result.status, 429);
        QCOMPARE(result.error, NetworkError::Kind::RateLimited);
        QCOMPARE(result.retryAfter, 120);
        QCOMPARE(server.requests.size(), 1);
        // A request that does not ask for retries is sent once, whatever the header says.
        server.requests.clear();
        server.handler = [](const TinyHttpServer::Seen &) {
            return TinyHttpServer::Answer{503, {}, {{"Retry-After", "1"}}};
        };
        request.retry = false;
        QCOMPARE(sendAndCheck(request).error, NetworkError::Kind::Maintenance);
        QCOMPARE(server.requests.size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestHttp)
#include "test_http.moc"
