// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Edit presets (EDIT-FORMAT §5): the file as the Apple app writes it, removal markers, the merge rule (the later
// change of each preset wins, to the millisecond) and the built-in looks.

#include "edit/EditPresets.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimeZone>

#include <atomic>
#include <mutex>

using namespace ncp::edit;
using namespace Qt::StringLiterals;

namespace {
QByteArray fixture()
{
    QFile file(QFINDTESTDATA("fixtures/edit-presets.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture edit-presets.json");
    return file.readAll();
}

/// The presets file on a WebDAV server of its own thread: GET, PROPFIND (depth 0) and PUT with If-Match /
/// If-None-Match, as Nextcloud answers them.
class PresetServer : public QObject
{
public:
    explicit PresetServer(QByteArray file) : m_file(std::move(file))
    {
        m_thread.start();
        moveToThread(&m_thread);
        QMetaObject::invokeMethod(this, [this] { listen(); }, Qt::BlockingQueuedConnection);
    }
    ~PresetServer() override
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
    QByteArray file() const
    {
        std::lock_guard lock(m_mutex);
        return m_file;
    }
    std::atomic<int> puts = 0;
    std::atomic<int> acceptedPuts = 0;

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
        while (true) {
            const qsizetype end = buffer.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QList<QByteArray> lines = buffer.left(end).split('\n');
            QHash<QByteArray, QByteArray> headers;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const qsizetype colon = lines[i].indexOf(':');
                if (colon > 0)
                    headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
            }
            const qsizetype length = headers.value("content-length").toLongLong();
            if (buffer.size() < end + 4 + length)
                return;
            const QByteArray body = buffer.mid(end + 4, length);
            buffer.remove(0, end + 4 + length);
            const QByteArray method = lines.value(0).split(' ').value(0);
            socket->write(answer(method, headers, body));
            socket->flush();
        }
    }

    QByteArray answer(const QByteArray &method, const QHash<QByteArray, QByteArray> &headers, const QByteArray &body)
    {
        std::lock_guard lock(m_mutex);
        const QByteArray etag = '"' + QByteArray::number(m_version) + '"';
        const auto reply = [&](const QByteArray &status, const QByteArray &content, const QByteArray &extra = {}) {
            return "HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(content.size()) +
                   "\r\nETag: " + etag + "\r\n" + extra + "\r\n" + content;
        };
        if (method == "GET")
            return reply("200 OK", m_file, "Content-Type: application/json\r\n");
        if (method == "PROPFIND") {
            const QByteArray xml = "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\"><d:response>"
                                   "<d:href>/remote.php/dav/files/alice/.nextcloud-photos/edit-presets.json</d:href>"
                                   "<d:propstat><d:prop><d:getetag>" +
                                   etag +
                                   "</d:getetag></d:prop>"
                                   "<d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response></d:multistatus>";
            return reply("207 Multi-Status", xml, "Content-Type: application/xml\r\n");
        }
        if (method == "PUT") {
            ++puts;
            const QByteArray ifMatch = headers.value("if-match");
            if (headers.contains("if-none-match") || ifMatch != etag)
                return reply("412 Precondition Failed", {});
            ++acceptedPuts;
            m_file = body;
            ++m_version;
            return "HTTP/1.1 204 No Content\r\nContent-Length: 0\r\nETag: \"" + QByteArray::number(m_version) +
                   "\"\r\n\r\n";
        }
        return reply("405 Method Not Allowed", {});
    }

    QThread m_thread;
    QTcpServer *m_server = nullptr;
    quint16 m_port = 0;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    mutable std::mutex m_mutex;
    QByteArray m_file;
    int m_version = 1;
};

EditRecipe warmLook()
{
    EditRecipe look;
    look.edits.adjustments.warmth = 0.25;
    return look;
}

EditPreset make(const char *id, qint64 ms, bool deleted = false)
{
    EditPreset p;
    p.id = QString::fromLatin1(id);
    p.name = p.id;
    p.updatedAt = QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC);
    p.deleted = deleted;
    return p;
}
} // namespace

class TestEditPresets : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void decodesTheAppleFile()
    {
        const auto presets = EditPresetFile::decode(fixture());
        QVERIFY(presets.has_value());
        // A preset of a newer recipe format is kept (not readable, so not shown); the removal marker stays.
        QCOMPARE(presets->size(), size_t(3));
        QVERIFY(!presets->at(2).readable);
        QCOMPARE(presets->at(2).id, u"NEWER"_s);
        const EditPreset &evening = presets->at(0);
        QCOMPARE(evening.name, QStringLiteral("Evening"));
        QCOMPARE(evening.updatedAt.toMSecsSinceEpoch() % 1000, 123);
        QCOMPARE(evening.recipe.edits.adjustments.warmth, 0.3);
        QCOMPARE(evening.recipe.edits.masks.size(), size_t(1));
        // A preset is a look: no geometry.
        QCOMPARE(evening.recipe.edits.rotation, 0);
        QVERIFY(presets->at(1).deleted);
        QVERIFY(!EditPresetFile::decode(QByteArray("{\"format\": \"something-else\", \"presets\": []}")).has_value());
    }

    void encodesWhatItReads()
    {
        const auto presets = *EditPresetFile::decode(fixture());
        const QByteArray json = EditPresetFile::encode(presets);
        const QJsonObject root = QJsonDocument::fromJson(json).object();
        QCOMPARE(root.value(u"format").toString(), EditPresetFile::format);
        QCOMPARE(root.value(u"presets").toArray().at(0).toObject().value(u"updatedAt").toString(),
                 QStringLiteral("2026-11-26T10:00:00.123Z"));
        QVERIFY(!root.value(u"presets").toArray().at(0).toObject().value(u"recipe").toObject().contains(u"geometry"));
        QCOMPARE(root.value(u"presets").toArray().at(1).toObject().value(u"deleted").toBool(), true);
        const auto again = EditPresetFile::decode(json);
        QVERIFY(again.has_value());
        QVERIFY(*again == presets);
    }

    void writesBackWhatItCannotRead()
    {
        // Another app's file: keys of its own at every level and a preset of a newer recipe format.
        const QByteArray json = R"({ "format": "nextcloud-photos-edit-presets", "version": 1, "sharedWith": ["bob"],
            "presets": [
              { "id": "A", "name": "Evening", "updatedAt": "2026-11-26T10:00:00.123Z", "colour": "orange",
                "recipe": { "format": "nextcloud-photos-edit", "version": 2, "adjustments": { "warmth": 0.3, "clarity": 0.4 },
                            "futureLook": { "grain": 0.2 } } },
              { "id": "NEWER", "name": "From the future", "updatedAt": "2026-11-26T12:00:00.000Z",
                "recipe": { "format": "nextcloud-photos-edit", "version": 9, "anything": [1, 2] } } ] })";
        const auto contents = EditPresetFile::read(json);
        QVERIFY(contents && !contents->newerVersion);
        QCOMPARE(contents->presets.size(), size_t(2));
        const QJsonObject root = QJsonDocument::fromJson(json).object();
        const QJsonObject written =
            QJsonDocument::fromJson(EditPresetFile::encode(contents->presets, contents->root)).object();
        QCOMPARE(written.value(u"sharedWith"_s), root.value(u"sharedWith"_s));
        const QJsonArray before = root.value(u"presets"_s).toArray();
        const QJsonArray after = written.value(u"presets"_s).toArray();
        QCOMPARE(after.size(), 2);
        // Unchanged presets are written as they were read, the unreadable one too.
        QCOMPARE(after[0].toObject(), before[0].toObject());
        QCOMPARE(after[1].toObject(), before[1].toObject());

        // A renamed preset keeps its other keys and its recipe's.
        auto renamed = contents->presets;
        renamed[0].name = u"Dusk"_s;
        renamed[0].updatedAt = renamed[0].updatedAt.addSecs(60);
        const QJsonObject first = QJsonDocument::fromJson(EditPresetFile::encode(renamed, contents->root))
                                      .object()
                                      .value(u"presets"_s)
                                      .toArray()[0]
                                      .toObject();
        QCOMPARE(first.value(u"name"_s).toString(), u"Dusk"_s);
        QCOMPARE(first.value(u"colour"_s).toString(), u"orange"_s);
        QCOMPARE(first.value(u"recipe"_s).toObject().value(u"futureLook"_s).toObject().value(u"grain"_s).toDouble(),
                 0.2);
        QCOMPARE(first.value(u"recipe"_s).toObject().value(u"adjustments"_s).toObject().value(u"clarity"_s).toDouble(),
                 0.4);

        // A newer file version is reported, never read as empty.
        const auto newer =
            EditPresetFile::read(R"({"format":"nextcloud-photos-edit-presets","version":2,"presets":[]})");
        QVERIFY(newer && newer->newerVersion);
        QVERIFY(!EditPresetFile::decode(R"({"format":"nextcloud-photos-edit-presets","version":2,"presets":[]})"));

        // The unreadable preset is not offered.
        QTemporaryDir dir;
        EditPresets presets({}, dir.filePath(u"presets.json"_s), nullptr);
        QVERIFY(presets.userPresets().empty());
    }

    void neverUploadsOverANewerFile()
    {
        const QByteArray newer =
            R"({"format":"nextcloud-photos-edit-presets","version":2,"presets":[{"id":"X","v2":true}]})";
        PresetServer server(newer);
        QTemporaryDir dir;
        const ncp::net::ServerConnection connection(server.url(), u"alice"_s, u"alice"_s, u"secret"_s);
        EditPresets presets(connection, dir.filePath(u"presets.json"_s), nullptr);
        QSignalSpy changed(&presets, &EditPresets::presetsChanged);
        presets.save(u"Mine"_s, warmLook());
        // The save, then the sync's result.
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 2, 10000);
        QTest::qWait(200);
        QCOMPARE(server.acceptedPuts.load(), 0);
        QCOMPARE(server.file(), newer);
        // Our preset stays here.
        QCOMPARE(presets.userPresets().size(), size_t(1));

        // Later syncs (another change, a restart) do not try again while the file is newer.
        const int attempts = server.puts.load();
        presets.rename(presets.userPresets().front().id, u"Mine too"_s);
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 4, 10000);
        QTest::qWait(200);
        EditPresets restarted(connection, dir.filePath(u"presets.json"_s), nullptr);
        QSignalSpy restartedChanged(&restarted, &EditPresets::presetsChanged);
        restarted.sync();
        QTRY_VERIFY_WITH_TIMEOUT(restartedChanged.count() >= 1, 10000);
        QTest::qWait(200);
        QCOMPARE(server.puts.load(), attempts);
        QCOMPARE(server.acceptedPuts.load(), 0);
        QCOMPARE(server.file(), newer);
        QCOMPARE(restarted.userPresets().size(), size_t(1));
    }

    void uploadKeepsOtherAppsPresets()
    {
        const QByteArray other = R"({ "format": "nextcloud-photos-edit-presets", "version": 1, "sharedWith": ["bob"],
            "presets": [ { "id": "NEWER", "name": "From the future", "updatedAt": "2026-11-26T12:00:00.000Z", "pinned": true,
                           "recipe": { "format": "nextcloud-photos-edit", "version": 9 } } ] })";
        PresetServer server(other);
        QTemporaryDir dir;
        const ncp::net::ServerConnection connection(server.url(), u"alice"_s, u"alice"_s, u"secret"_s);
        EditPresets presets(connection, dir.filePath(u"presets.json"_s), nullptr);
        presets.save(u"Mine"_s, warmLook());
        QTRY_VERIFY_WITH_TIMEOUT(server.acceptedPuts.load() >= 1, 10000);
        const QJsonObject root = QJsonDocument::fromJson(server.file()).object();
        QCOMPARE(root.value(u"sharedWith"_s).toArray().size(), 1);
        const QJsonArray list = root.value(u"presets"_s).toArray();
        QCOMPARE(list.size(), 2);
        const QJsonObject kept = QJsonDocument::fromJson(other).object().value(u"presets"_s).toArray()[0].toObject();
        QVERIFY(list.contains(kept));
        QCOMPARE(presets.userPresets().size(), size_t(1));
    }

    void mergeKeepsTheLaterChangeOfEach()
    {
        // Local renamed A later; the server removed B later than our change; C only here, D only there.
        const std::vector<EditPreset> local{make("A", 2000), make("B", 1000), make("C", 500)};
        const std::vector<EditPreset> remote{make("A", 1500), make("B", 1001, true), make("D", 700)};
        const auto merged = EditPresetFile::merge(local, remote);
        QCOMPARE(merged.size(), size_t(4));
        const auto find = [&](const char *id) {
            return *std::find_if(merged.begin(), merged.end(), [&](const EditPreset &p) { return p.id == QLatin1String(id); });
        };
        QCOMPARE(find("A").updatedAt.toMSecsSinceEpoch(), 2000);
        QVERIFY(find("B").deleted);
        QCOMPARE(find("C").updatedAt.toMSecsSinceEpoch(), 500);
        QCOMPARE(find("D").updatedAt.toMSecsSinceEpoch(), 700);
        // Oldest first.
        QVERIFY(std::is_sorted(merged.begin(), merged.end(), [](const EditPreset &a, const EditPreset &b) { return a.updatedAt < b.updatedAt; }));
    }

    void builtInLooks()
    {
        const auto builtIn = EditPresetFile::builtIn();
        QCOMPARE(builtIn.size(), size_t(8));
        for (const auto &p : builtIn) {
            QVERIFY(p.isBuiltIn());
            QVERIFY(!p.recipe.edits.isIdentity());
        }
        QCOMPARE(builtIn[5].recipe.edits.masks.front().target, MaskTarget::Sky);
    }
};

QTEST_GUILESS_MAIN(TestEditPresets)
#include "test_editpresets.moc"
