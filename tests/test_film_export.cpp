// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// win-verify: the video exports end to end on this platform's encoder (SPEC-2026-11-27 §7.1, SPEC §13): a film of cards
// with the Cinematic score (H.264 + AAC, the Year in Review's path through FilmExporter::startCards, which renders with
// the film's FilmFrameRenderer like a memory film), the then-and-now time-lapse (FilmExporter::startFrames with
// ThenNowVideo, no sound) and HEVC where the platform encodes it. Qt's FFmpeg backend on Windows and Linux,
// AVAssetWriter on the Mac. Each MP4 is read back (the container's duration, tracks, codecs and size; a decoded picture
// that is not black); NCP_TEST_OUTPUT_DIR keeps the files (the Windows CI checks them with ffprobe). Skipped where
// nothing can encode MP4 (NCP_REQUIRE_MEDIA_BACKEND=1 makes that a failure).

#include "domain/FilmPlan.h"
#include "domain/FilmScore.h"
#include "media/ThenNowVideo.h"
#include "media/VideoPoster.h"
#include "ui/FilmController.h"
#include "ui/FilmExporter.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

namespace {

/// What the MP4 container says (read with a small box parser, independent of any media backend).
struct ReadBack
{
    bool loaded = false;
    qint64 durationMs = 0;
    bool hasVideo = false;
    bool hasAudio = false;
    QSize resolution;
    QStringList codecs;
};

quint32 be32(const QByteArray &data, qsizetype at)
{
    if (at + 4 > data.size())
        return 0;
    const auto *p = reinterpret_cast<const uchar *>(data.constData() + at);
    return quint32(p[0]) << 24 | quint32(p[1]) << 16 | quint32(p[2]) << 8 | quint32(p[3]);
}

quint64 be64(const QByteArray &data, qsizetype at)
{
    return quint64(be32(data, at)) << 32 | be32(data, at + 4);
}

/// Calls `visit(type, payloadStart, payloadEnd)` for the boxes in [begin, end); descends into the containers.
void walkBoxes(const QByteArray &data, qsizetype begin, qsizetype end, ReadBack &result, QByteArray &handler)
{
    qsizetype at = begin;
    while (at + 8 <= end) {
        quint64 size = be32(data, at);
        const QByteArray type = data.mid(at + 4, 4);
        qsizetype header = 8;
        if (size == 1) {
            size = be64(data, at + 8);
            header = 16;
        } else if (size == 0) {
            size = quint64(end - at);
        }
        if (size < quint64(header) || at + qsizetype(size) > end)
            return;
        const qsizetype payload = at + header;
        const qsizetype boxEnd = at + qsizetype(size);
        if (type == "moov" || type == "trak" || type == "mdia" || type == "minf" || type == "stbl") {
            if (type == "trak")
                handler.clear();
            walkBoxes(data, payload, boxEnd, result, handler);
        } else if (type == "mvhd") {
            const bool v1 = data.at(payload) == 1;
            const quint32 timescale = be32(data, payload + (v1 ? 20 : 12));
            const quint64 duration = v1 ? be64(data, payload + 24) : be32(data, payload + 16);
            if (timescale > 0)
                result.durationMs = qint64(duration * 1000 / timescale);
            result.loaded = true;
        } else if (type == "tkhd") {
            const qsizetype widthAt = boxEnd - 8; // 16.16 fixed point width and height end the box
            const int width = int(be32(data, widthAt) >> 16);
            const int height = int(be32(data, widthAt + 4) >> 16);
            if (width > 0 && height > 0)
                result.resolution = QSize(width, height);
        } else if (type == "hdlr") {
            handler = data.mid(payload + 8, 4);
            result.hasVideo = result.hasVideo || handler == "vide";
            result.hasAudio = result.hasAudio || handler == "soun";
        } else if (type == "stsd") {
            result.codecs.append(QString::fromLatin1(data.mid(payload + 12, 4)));
        }
        at = boxEnd;
    }
}

ReadBack readBack(const QString &path)
{
    ReadBack result;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return result;
    const QByteArray data = file.readAll();
    QByteArray handler;
    walkBoxes(data, 0, data.size(), result, handler);
    return result;
}

QImage card(const QColor &color, const QString &text)
{
    QImage image(720, 1280, QImage::Format_RGB32);
    image.fill(color);
    QPainter painter(&image);
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setPixelSize(96);
    painter.setFont(font);
    painter.drawText(image.rect(), Qt::AlignCenter, text);
    return image;
}

} // namespace

/// No encoder for MP4 here: skipped, or a failure where one is required.
#define skipOrFail(message)                                                                                            \
    do {                                                                                                               \
        if (qEnvironmentVariableIntValue("NCP_REQUIRE_MEDIA_BACKEND") == 1)                                            \
            QFAIL(message);                                                                                            \
        QSKIP(message);                                                                                                \
    } while (false)

class TestFilmExport : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cardsFilmWithMusic();
    void thenAndNowTimeLapse();
    void hevc();

private:
    QString outputPath(const QString &name) const;
    bool runExport(ui::FilmExporter &exporter, int timeoutMs);

    QTemporaryDir m_dir;
};

void TestFilmExport::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QVERIFY(m_dir.isValid());
    const QStringList codecs = ui::FilmExporter::availableCodecs();
    qInfo("MP4 video codecs: %s", qPrintable(codecs.join(u", "_s)));
    if (!codecs.contains(u"h264"_s))
        skipOrFail("No H.264 encoder in this environment: the video exports are not tested here.");
}

QString TestFilmExport::outputPath(const QString &name) const
{
    const QString keep = qEnvironmentVariable("NCP_TEST_OUTPUT_DIR");
    if (!keep.isEmpty()) {
        QDir().mkpath(keep);
        return QDir(keep).filePath(name);
    }
    return m_dir.filePath(name);
}

bool TestFilmExport::runExport(ui::FilmExporter &exporter, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    if (!exporter.running())
        return false;
    while (exporter.running() && clock.elapsed() < timeoutMs)
        QTest::qWait(100);
    qInfo("export took %lld ms: %s", clock.elapsed(), exporter.error().isEmpty() ? "done" : qPrintable(exporter.error()));
    return !exporter.running() && exporter.finished() && exporter.error().isEmpty();
}

void TestFilmExport::cardsFilmWithMusic()
{
    ui::FilmExporter exporter;
    exporter.setResolution(720);
    exporter.setCodec(u"h264"_s);
    exporter.addCard(QVariant::fromValue(card(QColor(0, 130, 201), u"2026"_s)));
    exporter.addCard(QVariant::fromValue(card(QColor(200, 60, 40), u"Trips"_s)));
    const QString path = outputPath(u"film-cards-h264.mp4"_s);
    exporter.startCards(u"Year in review"_s, path);
    QVERIFY2(runExport(exporter, 240'000), qPrintable(exporter.error()));
    QCOMPARE(exporter.outputPath(), path);
    QVERIFY(QFileInfo(path).size() > 10'000);
    const double expected = domain::FilmPlan::cards(2, domain::FilmScore(domain::FilmMood::Cinematic).rhythm()).duration();
    const ReadBack video = readBack(path);
    qInfo("cards film: %lld ms (planned %.0f ms), video %d, audio %d, %dx%d, %s", video.durationMs, expected * 1000,
          video.hasVideo, video.hasAudio, video.resolution.width(), video.resolution.height(), qPrintable(video.codecs.join(u", "_s)));
    QVERIFY(video.loaded);
    QVERIFY(video.hasVideo);
    QVERIFY(video.hasAudio); // the score as AAC
    QVERIFY(video.codecs.contains(u"avc1"_s));
    QVERIFY(video.codecs.contains(u"mp4a"_s));
    QVERIFY(std::abs(double(video.durationMs) - expected * 1000) < 700);
    if (video.resolution.isValid())
        QCOMPARE(video.resolution, QSize(720, 1280));
    const auto poster = media::VideoPoster::fromFile(path, 512);
    QVERIFY2(!poster.image.isNull(), qPrintable(poster.detail));
    QVERIFY(!media::VideoPoster::isBlack(poster.image));
}

void TestFilmExport::thenAndNowTimeLapse()
{
    QImage red(400, 300, QImage::Format_RGB32);
    red.fill(Qt::red);
    QImage blue(400, 300, QImage::Format_RGB32);
    blue.fill(Qt::blue);
    QImage green(400, 300, QImage::Format_RGB32);
    green.fill(Qt::green);
    // As ThenNowModel::exportVideo does it.
    const QSize size = media::ThenNowVideo::size({red, blue, green}, 720);
    QCOMPARE(size, QSize(1280, 720));
    auto video = std::make_shared<media::ThenNowVideo>(
        std::vector<media::ThenNowVideo::Frame>{{red, u"2014"_s}, {blue, u"2019"_s}, {green, u"2025"_s}}, size, media::ThenNowVideo::plan(3));
    ui::FilmExporter exporter;
    exporter.setCodec(u"h264"_s);
    const QString path = outputPath(u"then-and-now-h264.mp4"_s);
    exporter.startFrames(u"Market square"_s, video->duration(), size, [video](double time) { return video->render(time); }, path);
    QVERIFY2(runExport(exporter, 240'000), qPrintable(exporter.error()));
    const ReadBack result = readBack(path);
    qInfo("time-lapse: %lld ms (planned %.0f ms), video %d, audio %d, %dx%d, %s", result.durationMs, video->duration() * 1000,
          result.hasVideo, result.hasAudio, result.resolution.width(), result.resolution.height(), qPrintable(result.codecs.join(u", "_s)));
    QVERIFY(result.loaded);
    QVERIFY(result.hasVideo);
    QVERIFY(!result.hasAudio);
    QCOMPARE(result.codecs, QStringList{u"avc1"_s});
    QVERIFY(std::abs(double(result.durationMs) - video->duration() * 1000) < 700);
    if (result.resolution.isValid())
        QCOMPARE(result.resolution, size);
    const auto poster = media::VideoPoster::fromFile(path, 512);
    QVERIFY2(!poster.image.isNull(), qPrintable(poster.detail));
    // A held year: one of the three colours fills the middle.
    const QColor middle = poster.image.pixelColor(poster.image.width() / 2, poster.image.height() / 3);
    qInfo("poster middle %s", qPrintable(middle.name()));
    QVERIFY(std::max({middle.red(), middle.green(), middle.blue()}) > 150);
}

void TestFilmExport::hevc()
{
    if (!ui::FilmExporter::availableCodecs().contains(u"hevc"_s))
        QSKIP("No HEVC encoder here.");
    auto video = std::make_shared<media::ThenNowVideo>(std::vector<media::ThenNowVideo::Frame>{}, QSize(640, 360),
                                                       media::ThenNowVideo::plan(0));
    ui::FilmExporter exporter;
    exporter.setCodec(u"hevc"_s);
    QCOMPARE(exporter.codec(), u"hevc"_s);
    const QString path = outputPath(u"then-and-now-hevc.mp4"_s);
    exporter.startFrames(u"Empty"_s, 2.0, QSize(640, 360), [video](double time) { return video->render(time); }, path);
    QVERIFY2(runExport(exporter, 240'000), qPrintable(exporter.error()));
    const ReadBack result = readBack(path);
    qInfo("hevc: %lld ms, %s", result.durationMs, qPrintable(result.codecs.join(u", "_s)));
    QVERIFY(result.loaded);
    QVERIFY(result.hasVideo);
    QVERIFY(result.codecs.contains(u"hvc1"_s) || result.codecs.contains(u"hev1"_s));
    exporter.setCodec(u"h264"_s); // the remembered choice back to the default
}

QTEST_MAIN(TestFilmExport)
#include "test_film_export.moc"
