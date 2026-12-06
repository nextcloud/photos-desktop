// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The one uploader (`net::Uploader`) against a small in-process WebDAV server: exact-path uploads that never
// overwrite, checksums and modification times, chunked upload v2 that resumes from the chunks the server has, and the
// backup's destination check (SPEC §7.17.4 layer 5) on top of it.

#include "backup/BackupEngine.h"
#include "backup/BackupLedger.h"
#include "backup/BackupNaming.h"
#include "backup/CaptureFreeUp.h"
#include "backup/FolderWatcher.h"
#include "backup/LocalFiles.h"
#include "backup/WatchBackend.h"
#include "net/Uploader.h"
#include "store/AccountStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QMap>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace ncp;
using namespace Qt::StringLiterals;

namespace {

/// Just enough of Nextcloud's WebDAV for uploads: files and folders below `/remote.php/dav/`, PROPFIND (depth 0/1),
/// PUT (with `If-None-Match: *`), MKCOL, MOVE of `uploads/<uid>/<folder>/.file` (chunking v2), DELETE.
class MockDav : public QObject
{
public:
    struct Entry
    {
        bool folder = false;
        QByteArray data;
        qint64 fileId = 0;
        /// `OC-Checksum` the upload sent (`SHA256:<hex>`), listed as `oc:checksums`.
        QByteArray checksum;
    };
    struct Seen
    {
        QByteArray method;
        QString path;
        QMap<QByteArray, QByteArray> headers;
    };

    QMap<QString, Entry> entries; // decoded path below /remote.php/dav, without a trailing slash
    QList<Seen> requests;
    qint64 nextId = 100;
    /// Paths the next PROPFIND does not list (a file that appears right after a name was found free).
    QSet<QString> hiddenOnce;
    /// SEARCH lists the user's files (as far as `propResponse` describes them) instead of nothing.
    bool searchListsFiles = false;
    /// Called before a request is answered: on the client's thread, inside its wait for the answer (where calls
    /// queued to the client arrive too).
    std::function<void(const Seen &)> before;
    /// Answers a request with this status and `interceptHeaders` instead; the request is not carried out.
    std::function<std::optional<int>(const Seen &)> intercept;
    QList<std::pair<QByteArray, QByteArray>> interceptHeaders;
    /// Requests that are carried out but not answered: the connection closes instead (a lost answer).
    std::function<bool(const Seen &)> loseAnswer;

    MockDav()
    {
        m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = m_server.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
        addFolder(u"files/alice"_s);
        addFolder(u"uploads/alice"_s);
    }

    QUrl url() const { return QUrl(u"http://127.0.0.1:%1"_s.arg(m_server.serverPort())); }
    void addFolder(const QString &path) { entries.insert(path, {true, {}, nextId++}); }
    void addFile(const QString &path, const QByteArray &data, const QByteArray &checksum = {})
    {
        entries.insert(path, {false, data, nextId++, checksum});
    }
    static QByteArray etagOf(const Entry &entry)
    {
        return "e" + QByteArray::number(entry.fileId) + "-" + QByteArray::number(entry.data.size());
    }
    int count(const QByteArray &method, const QString &contains = {}) const
    {
        return int(std::count_if(requests.begin(), requests.end(),
                                 [&](const Seen &s) { return s.method == method && s.path.contains(contains); }));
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
            QMap<QByteArray, QByteArray> headers;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines[i].trimmed();
                const qsizetype colon = line.indexOf(':');
                if (colon > 0)
                    headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
            }
            const qint64 length = headers.value("content-length", "0").toLongLong();
            if (buffer.size() < end + 4 + length)
                return;
            const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
            const QByteArray body = buffer.mid(end + 4, length);
            buffer.remove(0, end + 4 + length);
            respond(socket, requestLine.value(0), requestLine.value(1), headers, body);
        }
    }

    static QString davPath(const QByteArray &target)
    {
        QString path = QUrl::fromPercentEncoding(QUrl(QString::fromUtf8(target)).path(QUrl::FullyEncoded).toUtf8());
        path.remove(0, path.indexOf(u"/remote.php/dav/"_s) + 16);
        while (path.endsWith(u'/'))
            path.chop(1);
        return path;
    }

    QString parentOf(const QString &path) const { return path.section(u'/', 0, -2); }

    QByteArray propResponse(const QString &path, const Entry &entry) const
    {
        QByteArray href = "/remote.php/dav/" + QUrl::toPercentEncoding(path, "/") + (entry.folder ? "/" : "");
        QByteArray props = "<oc:fileid>" + QByteArray::number(entry.fileId) + "</oc:fileid><d:getetag>\"" +
                           etagOf(entry) + "\"</d:getetag>";
        if (!entry.checksum.isEmpty())
            props += "<oc:checksums><oc:checksum>" + entry.checksum + "</oc:checksum></oc:checksums>";
        if (entry.folder)
            props += "<d:resourcetype><d:collection/></d:resourcetype>";
        else
            props += "<d:resourcetype/><oc:size>" + QByteArray::number(entry.data.size()) + "</oc:size><d:getcontentlength>" +
                     QByteArray::number(entry.data.size()) + "</d:getcontentlength>";
        return "<d:response><d:href>" + href + "</d:href><d:propstat><d:prop>" + props +
               "</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>";
    }

    void send(QTcpSocket *socket, int status, const QByteArray &body = {}, const QList<std::pair<QByteArray, QByteArray>> &headers = {})
    {
        if (std::exchange(m_lose, false)) {
            socket->abort();
            return;
        }
        QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
        for (const auto &[name, value] : headers)
            out += name + ": " + value + "\r\n";
        out += "\r\n" + body;
        socket->write(out);
        socket->flush();
    }

    void respond(QTcpSocket *socket, const QByteArray &method, const QByteArray &target,
                 const QMap<QByteArray, QByteArray> &headers, const QByteArray &body)
    {
        const QString path = davPath(target);
        requests.append({method, path, headers});
        const Seen seen = requests.last();
        if (before)
            before(seen);
        if (intercept) {
            if (const auto status = intercept(seen))
                return send(socket, *status, {}, interceptHeaders);
        }
        m_lose = loseAnswer && loseAnswer(seen);
        if (method == "PROPFIND") {
            const auto it = entries.constFind(path);
            if (it == entries.constEnd() || hiddenOnce.remove(path))
                return send(socket, 404);
            QByteArray xml = "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\" xmlns:oc=\"http://owncloud.org/ns\" "
                             "xmlns:nc=\"http://nextcloud.org/ns\">";
            xml += propResponse(path, *it);
            if (headers.value("depth") == "1" && it->folder) {
                for (auto child = entries.constBegin(); child != entries.constEnd(); ++child) {
                    if (parentOf(child.key()) == path)
                        xml += propResponse(child.key(), *child);
                }
            }
            xml += "</d:multistatus>";
            return send(socket, 207, xml, {{"Content-Type", "application/xml; charset=utf-8"}});
        }
        if (method == "SEARCH" && searchListsFiles) {
            QByteArray xml =
                "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\" xmlns:oc=\"http://owncloud.org/ns\" "
                "xmlns:nc=\"http://nextcloud.org/ns\">";
            for (auto it = entries.constBegin(); it != entries.constEnd(); ++it) {
                if (!it->folder && it.key().startsWith(u"files/"_s))
                    xml += propResponse(it.key(), *it);
            }
            return send(socket, 207, xml + "</d:multistatus>", {{"Content-Type", "application/xml; charset=utf-8"}});
        }
        if (method == "SEARCH" || method == "REPORT") // reconciliation and indexing: nothing on this server
            return send(socket, 207, "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\"></d:multistatus>",
                        {{"Content-Type", "application/xml; charset=utf-8"}});
        if (method == "MKCOL") {
            if (entries.contains(path))
                return send(socket, 405);
            if (!entries.contains(parentOf(path)))
                return send(socket, 409);
            addFolder(path);
            return send(socket, 201);
        }
        if (method == "PUT") {
            if (headers.value("if-none-match") == "*" && entries.contains(path))
                return send(socket, 412);
            if (!entries.contains(parentOf(path)))
                return send(socket, 409);
            const bool existed = entries.contains(path);
            addFile(path, body, headers.value("oc-checksum"));
            const QByteArray id = QByteArray::number(entries[path].fileId).rightJustified(8, '0') + "ocinstance";
            return send(socket, existed ? 204 : 201, {},
                        {{"OC-FileId", id}, {"OC-ETag", "\"" + etagOf(entries[path]) + "\""}});
        }
        if (method == "MOVE") {
            const QString destination = davPath(headers.value("destination"));
            const QString folder = parentOf(path);
            if (!entries.contains(folder))
                return send(socket, 404);
            if (headers.value("overwrite") == "F" && entries.contains(destination))
                return send(socket, 412);
            QByteArray data;
            for (int index = 1;; ++index) {
                const auto chunk = entries.constFind(folder + u'/' + QString::number(index));
                if (chunk == entries.constEnd())
                    break;
                data += chunk->data;
            }
            if (headers.contains("oc-total-length") && headers.value("oc-total-length").toLongLong() != data.size())
                return send(socket, 400);
            for (auto it = entries.begin(); it != entries.end();) {
                it = (it.key() == folder || it.key().startsWith(folder + u'/')) ? entries.erase(it) : std::next(it);
            }
            addFile(destination, data, headers.value("oc-checksum"));
            const QByteArray id = QByteArray::number(entries[destination].fileId).rightJustified(8, '0') + "ocinstance";
            return send(socket, 201, {}, {{"OC-FileId", id}});
        }
        if (method == "DELETE") {
            for (auto it = entries.begin(); it != entries.end();)
                it = (it.key() == path || it.key().startsWith(path + u'/')) ? entries.erase(it) : std::next(it);
            return send(socket, 204);
        }
        send(socket, 405);
    }

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    bool m_lose = false;
};

QString writeFile(const QTemporaryDir &dir, const QString &name, const QByteArray &data)
{
    const QString path = dir.filePath(name);
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(data);
    return path;
}

QByteArray pattern(qint64 size)
{
    QByteArray data(size, Qt::Uninitialized);
    for (qint64 i = 0; i < size; ++i)
        data[i] = char('a' + (i * 7 + i / 1000) % 26);
    return data;
}

QString hexSha(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

struct CardImport
{
    QTemporaryDir dir;
    QString database;
    QString card;

    CardImport()
    {
        database = dir.filePath(u"library.sqlite"_s);
        store::AccountStore store(database);
        store.migrate();
        card = dir.filePath(u"card"_s);
        QDir().mkpath(card + u"/DCIM/100CANON"_s);
    }
    QString put(const QString &relative, const QByteArray &data) const
    {
        QFile file(card + u'/' + relative);
        if (file.open(QIODevice::WriteOnly))
            file.write(data);
        return file.fileName();
    }
    backup::ImportRequest request(const QStringList &relativePaths) const
    {
        backup::ImportRequest r;
        r.deviceId = u"card-1"_s;
        r.root = card;
        r.relativePaths = relativePaths;
        r.folder = u"/Photos"_s;
        return r;
    }
};

/// A watched folder with photos that are old enough to be taken, and the settings of a backup of it to `/Photos`.
struct BackupFolder : CardImport
{
    static inline const QString sourceId = u"folder:test"_s;
    static inline const QString prefix = u"DCIM/100CANON/"_s;

    /// A file whose time is `minutesAgo` (the oldest goes first in a pass).
    QString add(const QString &name, const QByteArray &data, int minutesAgo) const
    {
        const QString path = put(prefix + name, data);
        QFile file(path);
        if (!file.open(QIODevice::ReadWrite) ||
            !file.setFileTime(QDateTime::currentDateTimeUtc().addSecs(-60 * minutesAgo),
                              QFileDevice::FileModificationTime))
            qFatal("could not set a file time");
        return path;
    }
    backup::BackupSettings settings() const
    {
        backup::BackupSettings s;
        s.enabled = true;
        s.firstRunConfirmed = true;
        s.folder = u"/Photos"_s;
        s.subfolders = backup::Subfolders::None;
        backup::BackupSource source;
        source.id = sourceId;
        source.path = card;
        s.sources = {source};
        return s;
    }
    std::optional<backup::LedgerEntry> row(const QString &name) const
    {
        store::AccountStore store(database);
        return backup::BackupLedger(store.db()).entry(sourceId, prefix + name);
    }
    /// Makes every write of the given kind to the ledger fail, as a full disk does.
    void breakLedger(const QString &operation) const
    {
        store::AccountStore store(database);
        store.db().exec(
            u"CREATE TRIGGER broken_%1 BEFORE %1 ON backupFile BEGIN SELECT RAISE(FAIL, 'database or disk is full'); END"_s
                .arg(operation));
    }
};

backup::ImportResult runImport(backup::BackupEngine &engine, const backup::ImportRequest &request)
{
    QSignalSpy finished(&engine, &backup::BackupEngine::importFinished);
    engine.importFiles(request);
    if (finished.size() != 1)
        qFatal("no import result");
    return finished.first().first().value<backup::ImportResult>();
}

} // namespace

class TestCaptureUpload : public QObject
{
    Q_OBJECT

    net::ServerConnection connectionTo(const MockDav &dav) { return {dav.url(), u"alice"_s, u"alice"_s, u"secret"_s}; }

private Q_SLOTS:
    void uploadToPutsWithChecksumAndTime()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        QTemporaryDir dir;
        const QByteArray data = "jpeg bytes";
        const QString local = writeFile(dir, u"a.jpg"_s, data);
        net::Uploader uploader(connectionTo(dav));
        net::Uploader::Options options;
        options.modifiedAt = 1'700'000'000;
        options.sha256 = hexSha(data);
        const auto uploaded = uploader.uploadTo(local, u"/Photos/a.jpg"_s, options);
        QVERIFY(uploaded.fileId > 0);
        QCOMPARE(uploaded.path, u"/Photos/a.jpg"_s);
        QCOMPARE(uploaded.size, data.size());
        QVERIFY(!uploaded.alreadyThere);
        QCOMPARE(dav.entries.value(u"files/alice/Photos/a.jpg"_s).data, data);
        const auto put = dav.requests.last();
        QCOMPARE(put.method, QByteArray("PUT"));
        QCOMPARE(put.headers.value("if-none-match"), QByteArray("*"));
        QCOMPARE(put.headers.value("oc-checksum"), "SHA256:" + hexSha(data).toLatin1());
        QCOMPARE(put.headers.value("x-oc-mtime"), QByteArray("1700000000"));
    }

    void uploadToNeverOverwrites()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        dav.addFile(u"files/alice/Photos/a.jpg"_s, "other content, other size");
        QTemporaryDir dir;
        const QString local = writeFile(dir, u"a.jpg"_s, "mine");
        net::Uploader uploader(connectionTo(dav));
        try {
            uploader.uploadTo(local, u"/Photos/a.jpg"_s, {});
            QFAIL("a taken name must not be overwritten");
        } catch (const net::NetworkError &error) {
            QCOMPARE(error.kind(), net::NetworkError::Kind::PreconditionFailed);
        }
        QCOMPARE(dav.entries.value(u"files/alice/Photos/a.jpg"_s).data, QByteArray("other content, other size"));
        // The same size there, but nothing says it is this content: not taken as this upload.
        dav.entries[u"files/alice/Photos/a.jpg"_s].data = "MINE";
        try {
            uploader.uploadTo(local, u"/Photos/a.jpg"_s, {});
            QFAIL("a file of the same size is not this upload");
        } catch (const net::NetworkError &error) {
            QCOMPARE(error.kind(), net::NetworkError::Kind::PreconditionFailed);
        }
        // Another checksum there: not this upload either.
        dav.entries[u"files/alice/Photos/a.jpg"_s].checksum = "SHA256:" + hexSha("MINE").toLatin1();
        QVERIFY_THROWS_EXCEPTION(net::NetworkError, uploader.uploadTo(local, u"/Photos/a.jpg"_s, {}));
        // The checksum this upload sends: its lost answer, taken as done.
        dav.entries[u"files/alice/Photos/a.jpg"_s].checksum = "SHA1:abc SHA256:" + hexSha("mine").toUpper().toLatin1();
        const auto found = uploader.uploadTo(local, u"/Photos/a.jpg"_s, {});
        QVERIFY(found.alreadyThere);
        QVERIFY(found.hasSha256(hexSha("mine")));
        QCOMPARE(found.fileId, dav.entries.value(u"files/alice/Photos/a.jpg"_s).fileId);
    }

    void manualUploadLostAnswerNeedsTheChecksum()
    {
        // `upload()` finds a free name, then a file of the same size takes it (412): not this upload → the next name.
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        QTemporaryDir dir;
        const QString local = writeFile(dir, u"b.jpg"_s, "mine");
        net::Uploader uploader(connectionTo(dav));
        dav.addFile(u"files/alice/Photos/b.jpg"_s, "MINE");
        dav.hiddenOnce.insert(u"files/alice/Photos/b.jpg"_s);
        const auto uploaded = uploader.upload(local, u"/Photos"_s, u"b.jpg"_s, std::nullopt);
        QCOMPARE(uploaded.path, u"/Photos/b (2).jpg"_s);
        QVERIFY(!uploaded.alreadyThere);
        QCOMPARE(dav.entries.value(u"files/alice/Photos/b.jpg"_s).data, QByteArray("MINE"));
        // With this upload's checksum there, it is this upload's lost answer.
        dav.entries[u"files/alice/Photos/b.jpg"_s].checksum = "SHA256:" + hexSha("mine").toLatin1();
        dav.hiddenOnce.insert(u"files/alice/Photos/b.jpg"_s);
        const auto again = uploader.upload(local, u"/Photos"_s, u"b.jpg"_s, std::nullopt);
        QCOMPARE(again.path, u"/Photos/b.jpg"_s);
        QVERIFY(again.alreadyThere);
    }

    void checksumsParsed()
    {
        const auto xml = dav::parseXml("<oc:checksums xmlns:oc=\"http://owncloud.org/ns\"><oc:checksum>SHA1:AB MD5:cd "
                                       "SHA256:EF01</oc:checksum><oc:checksum>ADLER32:9</oc:checksum></oc:checksums>");
        QVERIFY(xml);
        QCOMPARE(net::Uploader::parseChecksums(&*xml),
                 (QStringList{u"sha1:ab"_s, u"md5:cd"_s, u"sha256:ef01"_s, u"adler32:9"_s}));
        QVERIFY(net::Uploader::parseChecksums(nullptr).isEmpty());
        net::UploadedFile file;
        file.checksums = net::Uploader::parseChecksums(&*xml);
        QVERIFY(file.hasSha256(u"EF01"_s));
        QVERIFY(!file.hasSha256(u"ab"_s));
        QVERIFY(!file.hasSha256({}));
    }

    void manualUploadRenames()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        dav.addFile(u"files/alice/Photos/a.jpg"_s, "x");
        QTemporaryDir dir;
        const QString local = writeFile(dir, u"a.jpg"_s, "y");
        net::Uploader uploader(connectionTo(dav));
        const auto uploaded = uploader.upload(local, u"/Photos"_s, u"a.jpg"_s, std::nullopt);
        QCOMPARE(uploaded.path, u"/Photos/a (2).jpg"_s);
        QCOMPARE(dav.entries.value(u"files/alice/Photos/a.jpg"_s).data, QByteArray("x"));
    }

    void chunkedResumes()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        QTemporaryDir dir;
        const QByteArray data = pattern(2500);
        const QString local = writeFile(dir, u"v.mov"_s, data);
        net::Uploader uploader(connectionTo(dav));
        uploader.chunkThreshold = 1000;
        uploader.chunkSize = 1000;
        // An earlier attempt left the first chunk (and a short second one) in the upload folder.
        const QString folder = net::Uploader::uploadFolderName(u"/Photos/v.mov"_s, data.size(),
                                                               net::Uploader::effectiveChunkSize(data.size(), 1000), hexSha(data));
        dav.addFolder(u"uploads/alice/"_s + folder);
        dav.addFile(u"uploads/alice/"_s + folder + u"/1"_s, data.left(1000));
        dav.addFile(u"uploads/alice/"_s + folder + u"/2"_s, data.mid(1000, 10));
        net::Uploader::Options options;
        options.sha256 = hexSha(data);
        options.modifiedAt = 42;
        const auto uploaded = uploader.uploadTo(local, u"/Photos/v.mov"_s, options);
        QVERIFY(uploaded.fileId > 0);
        QCOMPARE(dav.entries.value(u"files/alice/Photos/v.mov"_s).data, data);
        // Chunk 1 was not sent again; 2 (short) and 3 were.
        QCOMPARE(dav.count("PUT", folder + u"/1"_s), 0);
        QCOMPARE(dav.count("PUT", folder + u"/2"_s), 1);
        QCOMPARE(dav.count("PUT", folder + u"/3"_s), 1);
        const auto move = std::find_if(dav.requests.begin(), dav.requests.end(), [](const auto &r) { return r.method == "MOVE"; });
        QVERIFY(move != dav.requests.end());
        QCOMPARE(move->headers.value("overwrite"), QByteArray("F"));
        QCOMPARE(move->headers.value("oc-checksum"), "SHA256:" + hexSha(data).toLatin1());
        QCOMPARE(move->headers.value("x-oc-mtime"), QByteArray("42"));
        QVERIFY(!dav.entries.contains(u"uploads/alice/"_s + folder));
    }

    void statAndExistingFile()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        dav.addFile(u"files/alice/Photos/a.jpg"_s, "12345");
        net::Uploader uploader(connectionTo(dav));
        QVERIFY(!uploader.stat(u"/Photos/missing.jpg"_s));
        const auto facts = uploader.stat(u"/Photos/a.jpg"_s);
        QVERIFY(facts);
        QCOMPARE(facts->size, 5);
        QVERIFY(facts->fileId > 0);
        QVERIFY(facts->checksums.isEmpty());
        QVERIFY(uploader.existingFile(u"/Photos/a.jpg"_s, 5));
        QVERIFY(!uploader.existingFile(u"/Photos/a.jpg"_s, 6));
        // With a hash, only a file whose checksum the server lists.
        QVERIFY(!uploader.existingFile(u"/Photos/a.jpg"_s, 5, hexSha("12345")));
        dav.entries[u"files/alice/Photos/a.jpg"_s].checksum = "SHA256:" + hexSha("12345").toLatin1();
        QVERIFY(uploader.existingFile(u"/Photos/a.jpg"_s, 5, hexSha("12345")));
        QVERIFY(!uploader.existingFile(u"/Photos/a.jpg"_s, 5, hexSha("54321")));
        uploader.ensureFolder(u"/Photos/2026/05"_s);
        QVERIFY(dav.entries.value(u"files/alice/Photos/2026/05"_s).folder);
    }

    // MARK: Backup layer 5 on the one uploader

    void backupDestinationCheck()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        dav.addFile(u"files/alice/Photos/IMG_1.JPG"_s, "same");    // same size as ours: already there
        dav.addFile(u"files/alice/Photos/IMG_2.JPG"_s, "different"); // another photo with this name
        QTemporaryDir dir;
        const QString one = writeFile(dir, u"IMG_1.JPG"_s, "SAME");
        const QString two = writeFile(dir, u"IMG_2.JPG"_s, "mine");
        net::Uploader uploader(connectionTo(dav));
        QSet<QString> reserved;

        const auto first = backup::BackupEngine::uploadChecked(uploader, one, u"/Photos"_s, u"IMG_1.JPG"_s, 4, 1000, hexSha("SAME"), reserved);
        QVERIFY(first.alreadyThere);
        QCOMPARE(first.path, u"/Photos/IMG_1.JPG"_s);
        QCOMPARE(dav.count("PUT"), 0);
        // Name and size only: not uploaded again, but nothing says it is this content.
        QVERIFY(!first.hasSha256(hexSha("SAME")));
        dav.entries[u"files/alice/Photos/IMG_1.JPG"_s].checksum = "SHA256:" + hexSha("SAME").toLatin1();
        reserved.clear();
        QVERIFY(backup::BackupEngine::uploadChecked(uploader, one, u"/Photos"_s, u"IMG_1.JPG"_s, 4, 1000,
                                                    hexSha("SAME"), reserved)
                    .hasSha256(hexSha("SAME")));

        const auto second = backup::BackupEngine::uploadChecked(uploader, two, u"/Photos"_s, u"IMG_2.JPG"_s, 4, 1000.7, hexSha("mine"), reserved);
        QVERIFY(!second.alreadyThere);
        QCOMPARE(second.path, u"/Photos/IMG_2 (2).JPG"_s);
        QCOMPARE(dav.entries.value(u"files/alice/Photos/IMG_2.JPG"_s).data, QByteArray("different"));
        QCOMPARE(dav.requests.last().headers.value("x-oc-mtime"), QByteArray("1000"));
        QCOMPARE(dav.requests.last().headers.value("oc-checksum"), "SHA256:" + hexSha("mine").toLatin1());
        QVERIFY(reserved.contains(u"IMG_2 (2).JPG"_s));

        // A name this pass reserved is skipped even before the server lists it.
        reserved.insert(u"IMG_3.JPG"_s);
        const QString three = writeFile(dir, u"IMG_3.JPG"_s, "abc");
        const auto third = backup::BackupEngine::uploadChecked(uploader, three, u"/Photos"_s, u"IMG_3.JPG"_s, 3, 0, {}, reserved);
        QCOMPARE(third.path, u"/Photos/IMG_3 (2).JPG"_s);
    }

    // MARK: Card import (SPEC §7.18)

    void cardImportKeepsThePause()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        CardImport card;
        card.put(u"DCIM/100CANON/IMG_0001.JPG"_s, "card photo one");
        backup::BackupEngine engine(card.database, connectionTo(dav), {}, {});
        engine.setPaused(true, u"Paused by you"_s);
        const auto result = runImport(engine, card.request({u"DCIM/100CANON/IMG_0001.JPG"_s}));
        QCOMPARE(result.uploaded, 1); // the user's import goes on through the pause
        QVERIFY(engine.isPaused());   // and the pause is still there afterwards

        // The backup is paused while the import uploads (a metered network, say): the pause holds afterwards.
        engine.setPaused(false, {});
        card.put(u"DCIM/100CANON/IMG_0002.JPG"_s, "card photo two");
        const auto pauseNow = connect(
            &engine, &backup::BackupEngine::statusChanged, &engine,
            [&engine](const backup::BackupStatus &status) {
                if (status.phase == backup::BackupStatus::Phase::Uploading)
                    engine.setPaused(true, u"Metered network"_s);
            },
            Qt::DirectConnection);
        QCOMPARE(runImport(engine, card.request({u"DCIM/100CANON/IMG_0002.JPG"_s})).uploaded, 1);
        disconnect(pauseNow);
        QVERIFY(engine.isPaused());
    }

    void cardDeleteAfterImportOnlyVerifiedAndOnlyToTheTrash()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        CardImport card;
        card.put(u"DCIM/100CANON/IMG_0001.JPG"_s, "uploaded now");
        card.put(u"DCIM/100CANON/IMG_0002.JPG"_s, "same size AB");
        card.put(u"DCIM/100CANON/IMG_0003.JPG"_s, "no trash here");
        dav.addFile(u"files/alice/Photos/IMG_0002.jpg"_s, "same size XY"); // name and size only, other content
        backup::BackupEngine engine(card.database, connectionTo(dav), {}, {});
        backup::BackupSettings settings;
        settings.subfolders = backup::Subfolders::None;
        engine.updateSettings(settings);
        QStringList trashed;
        engine.setMoveToTrash([&trashed](const QString &path) {
            if (path.endsWith(u"IMG_0003.JPG"_s))
                return false; // a card without a trash
            trashed.append(QFileInfo(path).fileName());
            return true;
        });
        auto request = card.request(
            {u"DCIM/100CANON/IMG_0001.JPG"_s, u"DCIM/100CANON/IMG_0002.JPG"_s, u"DCIM/100CANON/IMG_0003.JPG"_s});
        request.deleteAfterUpload = true;
        const auto result = runImport(engine, request);
        QCOMPARE(result.uploaded, 2);
        QCOMPARE(result.alreadyThere, 1);
        QCOMPARE(trashed, QStringList{u"IMG_0001.JPG"_s});
        QCOMPARE(result.deleted, 1);
        QCOMPARE(result.keptUnverified, 1); // IMG_0002: same name and size on the server is not a verified copy
        QCOMPARE(result.trashFailed, 1);    // IMG_0003: stays, not deleted outright
        QVERIFY(QFileInfo::exists(card.card + u"/DCIM/100CANON/IMG_0002.JPG"_s));
        QVERIFY(QFileInfo::exists(card.card + u"/DCIM/100CANON/IMG_0003.JPG"_s));
        QCOMPARE(dav.entries.value(u"files/alice/Photos/IMG_0002.jpg"_s).data, QByteArray("same size XY"));
    }

    // MARK: Watched folders (SPEC §7.17.1)

    void futureTimesSettleAfterTwoPasses()
    {
        // A camera with a wrong clock: the file's time is a day ahead and never "10 seconds old".
        qputenv("NCP_DESKTOP_CLIENT_CFG", "/nonexistent/nextcloud.cfg");
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        CardImport folder;
        const QString path = folder.put(u"DCIM/100CANON/IMG_0001.JPG"_s, "from the future");
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTimeUtc().addDays(1), QFileDevice::FileModificationTime));
        }
        backup::BackupEngine engine(folder.database, connectionTo(dav), {}, {});
        backup::BackupSettings settings;
        settings.enabled = true;
        settings.firstRunConfirmed = true;
        backup::BackupSource source;
        source.id = u"folder:test"_s;
        source.path = folder.card;
        settings.sources = {source};
        engine.updateSettings(settings);
        backup::BackupStatus last;
        connect(&engine, &backup::BackupEngine::statusChanged, &engine,
                [&last](const backup::BackupStatus &s) { last = s; });

        engine.runPass(false);
        QCOMPARE(last.retryIn, int(backup::LocalFiles::stableSeconds) + 2); // seen once: wait
        QCOMPARE(last.uploadedThisPass, 0);
        engine.runPass(false);
        QCOMPARE(last.retryIn, 0); // the same size and time again: taken
        QCOMPARE(last.uploadedThisPass, 1);

        // A file that keeps changing is looked at again soon only a limited number of times.
        const QString growing = folder.put(u"DCIM/100CANON/IMG_0002.JPG"_s, "x");
        int retries = 0;
        for (int pass = 0; pass < backup::BackupEngine::maxUnstableRetries + 5; ++pass) {
            QFile file(growing);
            QVERIFY(file.open(QIODevice::Append));
            file.write("x");
            file.close();
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTimeUtc().addDays(1), QFileDevice::FileModificationTime));
            file.close();
            engine.runPass(false);
            retries += last.retryIn > 0 ? 1 : 0;
        }
        QCOMPARE(retries, backup::BackupEngine::maxUnstableRetries);
    }

    // MARK: Backup passes and their errors (SPEC §7.17.4–5)

    void unreadableFileDoesNotStallThePass()
    {
#ifdef Q_OS_WIN
        QSKIP("File permissions that forbid reading are not set this way on Windows.");
#else
        qputenv("NCP_DESKTOP_CLIENT_CFG", "/nonexistent/nextcloud.cfg");
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        BackupFolder folder;
        const QString first = folder.add(u"IMG_0001.JPG"_s, "the oldest photo", 60);
        folder.add(u"IMG_0002.JPG"_s, "the second photo!", 50);
        const QString never = folder.add(u"IMG_0003.JPG"_s, "never readable", 40);
        QVERIFY(QFile::setPermissions(never, {}));
        if (QFile(never).open(QIODevice::ReadOnly))
            QSKIP("This user reads files without permission (root).");
        const auto restore = qScopeGuard([&] {
            QFile::setPermissions(first, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            QFile::setPermissions(never, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        });
        backup::BackupEngine engine(folder.database, connectionTo(dav), {}, {});
        auto settings = folder.settings();
        settings.firstRunConfirmed = false;
        engine.updateSettings(settings);
        backup::BackupStatus last;
        connect(&engine, &backup::BackupEngine::statusChanged, &engine,
                [&last](const backup::BackupStatus &s) { last = s; });

        // The first run hashes and waits for the user: two files to upload, one that could not be read.
        engine.runPass(false);
        QCOMPARE(last.phase, backup::BackupStatus::Phase::AwaitingConfirmation);
        QVERIFY(!folder.row(u"IMG_0001.JPG"_s)->sha256.isEmpty());
        QVERIFY(folder.row(u"IMG_0003.JPG"_s)->state == backup::LedgerState::Failed);
        QCOMPARE(folder.row(u"IMG_0003.JPG"_s)->attempts, 1);

        // The oldest file cannot be read any more when its upload comes: that file fails, the pass goes on.
        QVERIFY(QFile::setPermissions(first, {}));
        settings.firstRunConfirmed = true;
        engine.updateSettings(settings);
        engine.runPass(false);
        QCOMPARE(last.phase, backup::BackupStatus::Phase::Incomplete);
        QCOMPARE(last.retryIn, 0);
        QCOMPARE(last.uploadedThisPass, 1);
        QVERIFY(dav.entries.contains(u"files/alice/Photos/IMG_0002.jpg"_s));
        const auto row = folder.row(u"IMG_0001.JPG"_s);
        QVERIFY(row->state == backup::LedgerState::Failed);
        QCOMPARE(row->attempts, 1);
        QVERIFY(!row->lastError.isEmpty());
        // The file that could not be hashed waits for its back-off: not read again in every pass.
        QCOMPARE(folder.row(u"IMG_0003.JPG"_s)->attempts, 1);
        // "Try again" reads both again at once.
        engine.runPass(true);
        QCOMPARE(last.phase, backup::BackupStatus::Phase::Incomplete);
        QCOMPARE(folder.row(u"IMG_0001.JPG"_s)->attempts, 2);
        QCOMPARE(folder.row(u"IMG_0003.JPG"_s)->attempts, 2);
        // Readable again: uploaded by the next forced pass.
        QVERIFY(QFile::setPermissions(first, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(QFile::setPermissions(never, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        engine.runPass(true);
        QCOMPARE(last.phase, backup::BackupStatus::Phase::UpToDate);
        QVERIFY(dav.entries.contains(u"files/alice/Photos/IMG_0001.jpg"_s));
        QVERIFY(dav.entries.contains(u"files/alice/Photos/IMG_0003.jpg"_s));
#endif
    }

    void localFileErrorsHaveTheirOwnKind()
    {
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        QTemporaryDir dir;
        net::Uploader uploader(connectionTo(dav));
        try {
            uploader.uploadTo(dir.filePath(u"missing.jpg"_s), u"/Photos/missing.jpg"_s, {});
            QFAIL("no error for a missing file");
        } catch (const net::NetworkError &error) {
            QCOMPARE(error.kind(), net::NetworkError::Kind::LocalFile);
            QVERIFY(!error.isTransient()); // not "the server cannot be reached"
            QVERIFY(!error.description().isEmpty());
        }
        QCOMPARE(dav.count("PUT"), 0);
    }

    void settingsAndFeaturesWaitForTheRunningPass()
    {
        qputenv("NCP_DESKTOP_CLIENT_CFG", "/nonexistent/nextcloud.cfg");
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        BackupFolder folder;
        folder.add(u"IMG_0001.JPG"_s, "the oldest photo", 60);
        folder.add(u"IMG_0002.JPG"_s, "the second photo!", 50);
        backup::BackupEngine engine(folder.database, connectionTo(dav), {}, {});
        engine.updateSettings(folder.settings());
        backup::BackupStatus last;
        connect(&engine, &backup::BackupEngine::statusChanged, &engine,
                [&last](const backup::BackupStatus &s) { last = s; });
        // What the model sends while a pass waits for the server arrives inside that wait: new server features during
        // the reconciliation's search (the object that runs the search must stay: it reads the answer, which lists a
        // file here, with its own members), and "backup off" during the first upload (the pass must not upload the
        // next file with settings that are gone).
        dav.addFile(u"files/alice/Documents.jpg"_s, "something else on the server");
        dav.searchListsFiles = true;
        int searches = 0;
        dav.before = [&](const MockDav::Seen &seen) {
            if (seen.method == "SEARCH" && searches++ == 0)
                engine.updateFeatures(ServerFeatures{});
            if (seen.method == "PUT" && dav.count("PUT") == 1) {
                // A pass that was asked for before the settings came runs after them, not with the old ones.
                engine.runPass(false);
                auto off = folder.settings();
                off.enabled = false;
                engine.updateSettings(off);
            }
        };
        engine.runPass(false);
        QVERIFY(searches >= 1);
        QCOMPARE(dav.count("PUT"), 1);
        QVERIFY(dav.entries.contains(u"files/alice/Photos/IMG_0001.jpg"_s));
        QVERIFY(!last.isRunning());
        // The settings are taken after the pass, which runs again with them: off.
        QTRY_COMPARE(last.phase, backup::BackupStatus::Phase::Off);
        QCOMPARE(dav.count("PUT"), 1);
        // On again: the rest goes up.
        dav.before = {};
        engine.updateSettings(folder.settings());
        engine.runPass(false);
        QCOMPARE(last.phase, backup::BackupStatus::Phase::UpToDate);
        QVERIFY(dav.entries.contains(u"files/alice/Photos/IMG_0002.jpg"_s));
    }

    void aBrokenLedgerEndsThePassWithAMessage()
    {
        qputenv("NCP_DESKTOP_CLIENT_CFG", "/nonexistent/nextcloud.cfg");
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        BackupFolder folder;
        folder.add(u"IMG_0001.JPG"_s, "the oldest photo", 60);
        backup::BackupStatus last;
        {
            // The ledger cannot be written (a full disk) while the pass looks through the folders.
            backup::BackupEngine engine(folder.database, connectionTo(dav), {}, {});
            engine.updateSettings(folder.settings());
            connect(&engine, &backup::BackupEngine::statusChanged, &engine,
                    [&last](const backup::BackupStatus &s) { last = s; });
            folder.breakLedger(u"INSERT"_s);
            engine.runPass(false);
            QCOMPARE(last.phase, backup::BackupStatus::Phase::Failed);
            QCOMPARE(last.blocker, u"localStorage"_s);
            // Plain words for the user; SQLite's own message is in the diagnostics log only.
            QCOMPARE(last.message, u"Nextcloud Photos could not write to its database on this computer. Check that the "
                                   u"disk is not full."_s);
            QCOMPARE(last.retryIn, 0);
            QCOMPARE(dav.count("PUT"), 0);
            // The next pass (the next start) ends the same way, without a crash.
            engine.runPass(false);
            QCOMPARE(last.blocker, u"localStorage"_s);

            // An import says so in its result.
            QSignalSpy finished(&engine, &backup::BackupEngine::importFinished);
            engine.importFiles(folder.request({u"DCIM/100CANON/IMG_0001.JPG"_s}));
            QCOMPARE(finished.size(), 1);
            const auto result = finished.first().first().value<backup::ImportResult>();
            QVERIFY(!result.error.isEmpty());
            QCOMPARE(result.uploaded, 0);
        }
        {
            // Forgetting a source cannot remove its rows.
            BackupFolder other;
            other.add(u"IMG_0001.JPG"_s, "the oldest photo", 60);
            backup::BackupEngine engine(other.database, connectionTo(dav), {}, {});
            auto settings = other.settings();
            settings.firstRunConfirmed = false;
            engine.updateSettings(settings);
            connect(&engine, &backup::BackupEngine::statusChanged, &engine,
                    [&last](const backup::BackupStatus &s) { last = s; });
            engine.runPass(false);
            QCOMPARE(last.phase, backup::BackupStatus::Phase::AwaitingConfirmation);
            other.breakLedger(u"DELETE"_s);
            engine.forgetSource(BackupFolder::sourceId);
            QCOMPARE(last.phase, backup::BackupStatus::Phase::Failed);
            QCOMPARE(last.blocker, u"localStorage"_s);
        }
        {
            // The database cannot be opened at all.
            backup::BackupEngine engine(folder.dir.filePath(u"card"_s), connectionTo(dav), {}, {});
            engine.updateSettings(folder.settings());
            connect(&engine, &backup::BackupEngine::statusChanged, &engine,
                    [&last](const backup::BackupStatus &s) { last = s; });
            last = {};
            engine.runPass(false);
            QCOMPARE(last.phase, backup::BackupStatus::Phase::Failed);
            QCOMPARE(last.blocker, u"localStorage"_s);
            QSignalSpy finished(&engine, &backup::BackupEngine::importFinished);
            engine.importFiles(folder.request({u"DCIM/100CANON/IMG_0001.JPG"_s}));
            QCOMPARE(finished.size(), 1);
            QVERIFY(!finished.first().first().value<backup::ImportResult>().error.isEmpty());
            engine.forgetSource(BackupFolder::sourceId);
        }
    }

    void aBrokenServerStopsThePassInsteadOfFailingEveryFile()
    {
        using Phase = backup::BackupStatus::Phase;
        qputenv("NCP_DESKTOP_CLIENT_CFG", "/nonexistent/nextcloud.cfg");
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        BackupFolder folder;
        folder.add(u"IMG_0001.JPG"_s, "the oldest photo", 60);
        folder.add(u"IMG_0002.JPG"_s, "the second photo!", 50);
        folder.add(u"IMG_0003.JPG"_s, "the third photo!!!", 40);
        backup::BackupEngine engine(folder.database, connectionTo(dav), {}, {});
        engine.updateSettings(folder.settings());
        backup::BackupStatus last;
        connect(&engine, &backup::BackupEngine::statusChanged, &engine,
                [&last](const backup::BackupStatus &s) { last = s; });

        // The reconciliation's search fails: the pass ends and waits; it does not go on saying that it is checking.
        int status = 500;
        dav.intercept = [&](const MockDav::Seen &seen) {
            return seen.method == "SEARCH" ? std::optional(status) : std::nullopt;
        };
        engine.runPass(false);
        QCOMPARE(last.phase, Phase::Paused);
        QVERIFY(!last.isRunning());
        QCOMPARE(last.retryIn, 120);
        // A search the server refuses for good: failed, with the reason.
        status = 400;
        engine.runPass(false);
        QCOMPARE(last.phase, Phase::Failed);
        QVERIFY(!last.message.isEmpty());
        QCOMPARE(dav.count("PUT"), 0);

        // Every upload fails with a server error: one file is tried, not all of them.
        dav.intercept = [](const MockDav::Seen &seen) {
            return seen.method == "PUT" ? std::optional(500) : std::nullopt;
        };
        engine.runPass(false);
        QCOMPARE(dav.count("PUT"), 1);
        QCOMPARE(last.phase, Phase::Paused);
        QCOMPARE(last.retryIn, 120);
        QCOMPARE(last.counts.failed, 1);
        QCOMPARE(last.counts.pending, 2);
        QCOMPARE(folder.row(u"IMG_0001.JPG"_s)->attempts, 1);
        // That file waits for its back-off now, so one the server fails on every time does not hold up the others.
        dav.requests.clear();
        dav.intercept = [](const MockDav::Seen &seen) {
            return seen.method == "PUT" && seen.path.contains(u"IMG_0001") ? std::optional(500) : std::nullopt;
        };
        engine.runPass(false);
        QCOMPARE(dav.count("PUT"), 2);
        QCOMPARE(last.phase, Phase::Incomplete);
        QCOMPARE(last.counts.failed, 1);
        QVERIFY(dav.entries.contains(u"files/alice/Photos/IMG_0002.jpg"_s));
        QVERIFY(dav.entries.contains(u"files/alice/Photos/IMG_0003.jpg"_s));

        // "Too many requests" with a time: the pass waits that long and no file is marked.
        folder.add(u"IMG_0004.JPG"_s, "the fourth photo!!!!", 30);
        folder.add(u"IMG_0005.JPG"_s, "the fifth photo!!!!!!", 20);
        dav.requests.clear();
        dav.intercept = [](const MockDav::Seen &seen) {
            return seen.method == "PUT" ? std::optional(429) : std::nullopt;
        };
        dav.interceptHeaders = {{"Retry-After", "45"}};
        engine.runPass(false);
        QCOMPARE(dav.count("PUT"), 1);
        QCOMPARE(last.phase, Phase::Paused);
        QCOMPARE(last.retryIn, 45);
        QCOMPARE(last.counts.failed, 1); // IMG_0001 from before only
        QVERIFY(folder.row(u"IMG_0004.JPG"_s)->state == backup::LedgerState::Pending);

        QCOMPARE(net::NetworkError::parseRetryAfter("120"), 120);
        QCOMPARE(net::NetworkError::parseRetryAfter(""), 0);
        QCOMPARE(net::NetworkError::parseRetryAfter("soon"), 0);
        QCOMPARE(net::NetworkError::parseRetryAfter("-5"), 0);
        QCOMPARE(net::NetworkError::parseRetryAfter("Wed, 21 Oct 2015 07:28:00 GMT"), 0); // in the past
        const QByteArray inAMinute =
            QLocale::c()
                .toString(QDateTime::currentDateTimeUtc().addSecs(60), u"ddd, dd MMM yyyy HH:mm:ss 'GMT'"_s)
                .toLatin1();
        const int parsed = net::NetworkError::parseRetryAfter(inAMinute);
        QVERIFY2(parsed >= 55 && parsed <= 60, inAMinute.constData());
    }

    void namesWithoutDigitsAreTheSameInEveryPass()
    {
        using backup::BackupNaming::stableCounter;
        QCOMPARE(stableCounter(u"00000000ab"_s), 0);
        QCOMPARE(stableCounter(u"0000270fab"_s), 9999);
        QCOMPARE(stableCounter(u"00002710ab"_s), 0);
        QCOMPARE(stableCounter(u"FFFFFFFFab"_s), 7295); // 4294967295 % 10000
        QCOMPARE(stableCounter(QString()), 0);

        qputenv("NCP_DESKTOP_CLIENT_CFG", "/nonexistent/nextcloud.cfg");
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        BackupFolder folder;
        // Two files of one size without a digit in their names, in the Files app's naming.
        const QByteArray beach = "a day on the beach", hills = "a day in the hills";
        const QString beachPath = folder.add(u"beach.jpg"_s, beach, 60);
        const QString hillsPath = folder.add(u"hills.jpg"_s, hills, 50);
        auto settings = folder.settings();
        settings.naming.style = backup::Naming::Style::FilesApp;
        const auto serverName = [&](const QString &path, const QByteArray &data) {
            const double time = double(QFileInfo(path).lastModified().toSecsSinceEpoch());
            return backup::BackupNaming::fileName(QFileInfo(path).fileName(), u"jpg"_s, false, time, settings.naming,
                                                  stableCounter(hexSha(data)));
        };
        {
            backup::BackupEngine engine(folder.database, connectionTo(dav), {}, {});
            engine.updateSettings(settings);
            engine.runPass(false);
        }
        QCOMPARE(dav.count("PUT"), 2);
        QVERIFY(dav.entries.contains(u"files/alice/Photos/"_s + serverName(beachPath, beach)));
        QVERIFY(dav.entries.contains(u"files/alice/Photos/"_s + serverName(hillsPath, hills)));
        QCOMPARE(folder.row(u"hills.jpg"_s)->serverPath, u"/Photos/"_s + serverName(hillsPath, hills));

        // A pass that does not know of the upload (its answer was lost, the ledger is new) and in which the file has
        // another place in the list gives it the same name: found there, not uploaded again under another name.
        QVERIFY(QFile::remove(beachPath));
        {
            store::AccountStore store(folder.database);
            store.db().exec(u"DELETE FROM backupFile"_s);
        }
        {
            backup::BackupEngine engine(folder.database, connectionTo(dav), {}, {});
            engine.updateSettings(settings);
            engine.runPass(false);
        }
        QCOMPARE(dav.count("PUT"), 2);
        const auto row = folder.row(u"hills.jpg"_s);
        QVERIFY(row->state == backup::LedgerState::Matched);
        QCOMPARE(row->serverPath, u"/Photos/"_s + serverName(hillsPath, hills));
        QVERIFY(row->matchedBy == backup::MatchReason::ServerHash);
    }

    void manualUploadLostAnswerIsFoundOnRetry()
    {
        // The PUT arrives, its answer does not (the connection breaks). The user's — or the queue's — next attempt
        // finds the name taken by this very file: done, no "c (2).jpg".
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        QTemporaryDir dir;
        const QString local = writeFile(dir, u"c.jpg"_s, "mine");
        net::Uploader uploader(connectionTo(dav));
        dav.loseAnswer = [](const MockDav::Seen &seen) { return seen.method == "PUT"; };
        QVERIFY_THROWS_EXCEPTION(net::NetworkError, uploader.upload(local, u"/Photos"_s, u"c.jpg"_s, std::nullopt));
        QCOMPARE(dav.entries.value(u"files/alice/Photos/c.jpg"_s).data, QByteArray("mine"));
        dav.loseAnswer = {};
        dav.requests.clear();
        const auto again = uploader.upload(local, u"/Photos"_s, u"c.jpg"_s, std::nullopt);
        QCOMPARE(again.path, u"/Photos/c.jpg"_s);
        QVERIFY(again.alreadyThere);
        QCOMPARE(again.fileId, dav.entries.value(u"files/alice/Photos/c.jpg"_s).fileId);
        QCOMPARE(dav.count("PUT"), 0);
        QVERIFY(!dav.entries.contains(u"files/alice/Photos/c (2).jpg"_s));
        // Another file of that name and size is another file: the next name, as before.
        const QString other = writeFile(dir, u"other.jpg"_s, "MINE");
        const auto second = uploader.upload(other, u"/Photos"_s, u"c.jpg"_s, std::nullopt);
        QCOMPARE(second.path, u"/Photos/c (2).jpg"_s);
        QVERIFY(!second.alreadyThere);
        // And that one is found under its numbered name when its upload is asked again.
        const auto secondAgain = uploader.upload(other, u"/Photos"_s, u"c.jpg"_s, std::nullopt);
        QCOMPARE(secondAgain.path, u"/Photos/c (2).jpg"_s);
        QVERIFY(secondAgain.alreadyThere);
        QVERIFY(!dav.entries.contains(u"files/alice/Photos/c (3).jpg"_s));
    }

    // MARK: Folder watching (SPEC §7.17.1)

    void fallbackWatcherListsFoldersOffItsThread()
    {
        // The fallback (QFileSystemWatcher per folder; the Mac's only way): the folders are listed on a worker thread,
        // so the watches follow `setRoots` a moment later, and new subfolders get theirs after things went quiet.
        const QByteArray saved = qgetenv("NCP_WATCH");
        qputenv("NCP_WATCH", "poll");
        const auto restore =
            qScopeGuard([&saved] { saved.isNull() ? qunsetenv("NCP_WATCH") : qputenv("NCP_WATCH", saved); });
        QTemporaryDir dir;
        const QString root = QDir(dir.path()).canonicalPath();
        QVERIFY(QDir(root).mkpath(u"Camera/2026"_s));
        backup::FolderWatcher watcher;
        QVERIFY(!watcher.isNative());
        QSignalSpy changed(&watcher, &backup::FolderWatcher::changed);
        watcher.setRoots({root}, {});
        QTRY_COMPARE(watcher.watchedFolders().size(), 3);
        QVERIFY(watcher.watchedFolders().contains(root + u"/Camera/2026"_s));
        QVERIFY(!watcher.isPolling());
        QVERIFY(QDir(root).mkpath(u"Camera/2027"_s));
        QTRY_VERIFY_WITH_TIMEOUT(watcher.watchedFolders().contains(root + u"/Camera/2027"_s), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 15000);
        // Other roots while nothing is quiet yet: the last ones asked for are the ones watched.
        QTemporaryDir otherDir;
        const QString other = QDir(otherDir.path()).canonicalPath();
        watcher.setRoots({root, other}, {});
        watcher.setRoots({other}, {});
        QTRY_COMPARE(watcher.watchedFolders(), QStringList{other});
    }

    void watchRelevantNames()
    {
        using backup::WatchBackend;
        QVERIFY(WatchBackend::isRelevantName(u"IMG_1.JPG"_s));
        QVERIFY(WatchBackend::isRelevantName(u"clip.mov"_s));
        QVERIFY(!WatchBackend::isRelevantName(u"IMG_1.JPG.part"_s));
        QVERIFY(!WatchBackend::isRelevantName(u"~$draft.jpg"_s));
        QVERIFY(!WatchBackend::isRelevantName(u".DS_Store"_s));
        QVERIFY(!WatchBackend::isRelevantName(QString()));
    }

    // MARK: Free up space (SPEC-2026-11-27 §8.1.6)

    void freeUpOnlyVerifiedUploads()
    {
        using namespace backup;
        LedgerEntry e;
        e.serverPath = u"/Photos/a.jpg"_s;
        e.sha256 = hexSha("a");
        e.state = LedgerState::Uploaded;
        QVERIFY(CaptureFreeUp::isVerifiable(e));
        e.state = LedgerState::Matched;
        // Only matches by content.
        for (auto reason : {MatchReason::OwnUpload, MatchReason::ServerHash}) {
            e.matchedBy = reason;
            QVERIFY(CaptureFreeUp::isVerifiable(e));
        }
        for (auto reason : {MatchReason::ServerDestination, MatchReason::ServerTimeSize, MatchReason::ServerTimeName,
                            MatchReason::DesktopClient, MatchReason::User}) {
            e.matchedBy = reason;
            QVERIFY(!CaptureFreeUp::isVerifiable(e));
        }
        e.state = LedgerState::Pending;
        QVERIFY(!CaptureFreeUp::isVerifiable(e));
        e.state = LedgerState::Uploaded;
        e.sha256.clear();
        QVERIFY(!CaptureFreeUp::isVerifiable(e));
        e.sha256 = hexSha("a");
        e.serverPath.clear();
        QVERIFY(!CaptureFreeUp::isVerifiable(e));
    }

    void serverContentChecks()
    {
        using namespace backup;
        LedgerEntry e;
        e.size = 4;
        e.sha256 = hexSha("abcd");
        e.state = LedgerState::Matched;
        e.matchedBy = MatchReason::ServerHash;
        e.serverFileId = 7;
        e.serverEtag = u"v1"_s;
        net::UploadedFile server;
        server.fileId = 7;
        server.size = 4;
        server.etag = u"v1"_s;
        // Same size, id and ETag, but no checksum and not our upload: not verified.
        QVERIFY(!CaptureFreeUp::serverHasContent(e, server));
        server.checksums = {u"sha256:"_s + hexSha("abcd")};
        QVERIFY(CaptureFreeUp::serverHasContent(e, server));
        server.fileId = 8; // another file with that content
        QVERIFY(!CaptureFreeUp::serverHasContent(e, server));
        server.fileId = 7;
        server.size = 5;
        QVERIFY(!CaptureFreeUp::serverHasContent(e, server));
        // Our own upload without a checksum on the server: still the version it created.
        server.size = 4;
        server.checksums.clear();
        e.state = LedgerState::Uploaded;
        e.matchedBy.reset();
        QVERIFY(CaptureFreeUp::serverHasContent(e, server));
        server.etag = u"v2"_s; // changed on the server since
        QVERIFY(!CaptureFreeUp::serverHasContent(e, server));
    }

    void freeUpPlanAndRun()
    {
        using namespace backup;
        MockDav dav;
        dav.addFolder(u"files/alice/Photos"_s);
        QTemporaryDir dir;
        const double now = 2'000'000'000;
        // `server`: the content on the server (empty: not there); `checksum`: whether the server lists its SHA-256.
        auto row = [&](const QString &name, const QByteArray &data, double age, const QByteArray &server,
                       bool checksum = true) {
            const QString path = writeFile(dir, name, data);
            const double mtime = now - age;
            QFile file(path);
            if (!file.open(QIODevice::ReadWrite))
                qFatal("test file");
            file.setFileTime(QDateTime::fromMSecsSinceEpoch(qint64(mtime * 1000), QTimeZone::UTC), QFileDevice::FileModificationTime);
            file.close();
            if (!server.isEmpty())
                dav.addFile(u"files/alice/Photos/"_s + name, server,
                            checksum ? "SHA256:" + hexSha(server).toLatin1() : QByteArray());
            LedgerEntry e;
            e.sourceId = u"folder:a"_s;
            e.relativePath = name;
            e.size = data.size();
            e.mtime = mtime;
            e.captureTime = mtime;
            e.sha256 = hexSha(data);
            e.state = LedgerState::Uploaded;
            e.serverPath = u"/Photos/"_s + name;
            if (!server.isEmpty())
                e.serverFileId = dav.entries.value(u"files/alice/Photos/"_s + name).fileId;
            return e;
        };
        const double day = 24 * 3600;
        std::vector<LedgerEntry> rows{row(u"old.jpg"_s, "old!", 90 * day, "old!"),
                                      row(u"recent.jpg"_s, "new!", 3 * day, "new!"),
                                      row(u"gone.jpg"_s, "gone", 90 * day, {}),        // not on the server any more
                                      row(u"other.jpg"_s, "othr", 90 * day, "othrxx"), // another size there
                                      row(u"twin.jpg"_s, "twin", 90 * day, "TWIN", false)}; // same size, other content
        LedgerEntry changed = row(u"changed.jpg"_s, "chg!", 90 * day, "chg!");
        changed.size = 99; // the local file is not the one that was uploaded
        rows.push_back(changed);
        LedgerEntry nameOnly = row(u"name.jpg"_s, "name", 90 * day, "name");
        nameOnly.state = LedgerState::Matched;
        nameOnly.matchedBy = MatchReason::ServerTimeName;
        rows.push_back(nameOnly);
        LedgerEntry sized = row(u"sized.jpg"_s, "size", 90 * day, "size");
        sized.state = LedgerState::Matched;
        sized.matchedBy = MatchReason::ServerDestination; // same name and size: never a reason to delete
        rows.push_back(sized);
        // Our own upload, no checksum on the server, but still the version our upload created (its ETag).
        LedgerEntry etag = row(u"etag.jpg"_s, "etag", 90 * day, "etag", false);
        etag.serverEtag = QString::fromLatin1(MockDav::etagOf(dav.entries.value(u"files/alice/Photos/etag.jpg"_s)));
        rows.push_back(etag);
        // Rewritten in place since the plan with the same size and time: read again before it goes.
        LedgerEntry rewritten = row(u"rewritten.jpg"_s, "rewr", 90 * day, "rewr");
        rows.push_back(rewritten);

        const auto plan = CaptureFreeUp::plan(rows, {{u"folder:a"_s, dir.path()}}, now);
        QCOMPARE(plan.count, 7); // old, recent, gone, other, twin, etag, rewritten
        QCOMPARE(plan.recentCount, 1);
        QCOMPARE(plan.bytes, 28);
        {
            const QString path = dir.filePath(u"rewritten.jpg"_s);
            const QDateTime time = QFileInfo(path).lastModified(QTimeZone::UTC);
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("REWR");
            file.close();
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(time, QFileDevice::FileModificationTime));
        }

        QStringList trashed;
        const auto trash = [&](const QString &path) { trashed.append(QFileInfo(path).fileName()); return true; };
        auto result = CaptureFreeUp::run(plan, false, connectionTo(dav), nullptr, trash);
        QCOMPARE(trashed, (QStringList{u"old.jpg"_s, u"etag.jpg"_s}));
        QCOMPARE(result.removed, 2);
        QCOMPARE(result.notVerified, 4); // gone, other, twin, rewritten
        QCOMPARE(result.bytes, 8);

        trashed.clear();
        result = CaptureFreeUp::run(plan, true, connectionTo(dav), nullptr, trash);
        QCOMPARE(trashed, (QStringList{u"old.jpg"_s, u"recent.jpg"_s, u"etag.jpg"_s}));
        QVERIFY(!result.cancelled);

        // Cancelled: stops after the file it is at.
        trashed.clear();
        const auto cancel = std::make_shared<net::CancelToken>();
        result = CaptureFreeUp::run(plan, true, connectionTo(dav), cancel, [&](const QString &path) {
            trashed.append(QFileInfo(path).fileName());
            cancel->cancel();
            return true;
        });
        QCOMPARE(trashed, QStringList{u"old.jpg"_s});
        QVERIFY(result.cancelled);
        QVERIFY(result.error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCaptureUpload)
#include "test_capture_upload.moc"
