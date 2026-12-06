// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// A scriptable HTTP server for tests of the network layer (QTcpServer on the test's thread; it answers while the test
// spins its event loop, or while a blocking client on the same thread runs its local one): `handler` sees each request
// and returns the answer, or nothing for a request that is never answered (a server that hangs). Unlike
// MockNextcloud.h it knows nothing about Nextcloud: status, headers and body are the test's.

#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMap>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <functional>
#include <optional>

namespace ncp::test {

class TinyHttpServer : public QObject
{
public:
    struct Seen
    {
        QByteArray method;
        QByteArray target;                    // path and query as sent
        QMap<QByteArray, QByteArray> headers; // lower-case names
        QByteArray body;
        qint64 at = 0; // milliseconds since the epoch
    };
    struct Answer
    {
        int status = 200;
        QByteArray body;
        QList<std::pair<QByteArray, QByteArray>> headers;
    };

    QList<Seen> requests;
    /// The answer to a request; `nullopt` leaves it unanswered for ever.
    std::function<std::optional<Answer>(const Seen &)> handler;

    TinyHttpServer()
    {
        m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = m_server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                    m_buffers.remove(socket);
                    socket->deleteLater();
                });
            }
        });
    }

    QUrl url(const QString &path = {}) const
    {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(m_server.serverPort()).arg(path));
    }
    int count(const QByteArray &targetContains = {}) const
    {
        int n = 0;
        for (const auto &seen : requests)
            n += targetContains.isEmpty() || seen.target.contains(targetContains) ? 1 : 0;
        return n;
    }

private:
    void read(QTcpSocket *socket)
    {
        QByteArray &buffer = m_buffers[socket];
        buffer += socket->readAll();
        for (;;) {
            const qsizetype end = buffer.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QList<QByteArray> lines = buffer.left(end).split('\n');
            Seen seen;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines[i].trimmed();
                const qsizetype colon = line.indexOf(':');
                if (colon > 0)
                    seen.headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
            }
            const qint64 length = seen.headers.value("content-length", "0").toLongLong();
            if (buffer.size() < end + 4 + length)
                return;
            const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
            seen.method = requestLine.value(0);
            seen.target = requestLine.value(1);
            seen.body = buffer.mid(end + 4, length);
            seen.at = QDateTime::currentMSecsSinceEpoch();
            buffer.remove(0, end + 4 + length);
            requests.append(seen);
            const auto answer = handler ? handler(seen) : std::optional<Answer>(Answer{});
            if (!answer)
                continue;
            QByteArray out = "HTTP/1.1 " + QByteArray::number(answer->status) +
                             " X\r\nContent-Length: " + QByteArray::number(answer->body.size()) + "\r\n";
            for (const auto &[name, value] : answer->headers)
                out += name + ": " + value + "\r\n";
            out += "\r\n" + answer->body;
            socket->write(out);
            socket->flush();
        }
    }

    // Before the server: its sockets report `disconnected` while it is destroyed.
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QTcpServer m_server;
};

} // namespace ncp::test
