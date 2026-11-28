// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// capture: cameras and phones over MTP/PTP (SPEC §8.2). Without a device the libgphoto2 backend is tested against
// gphoto2's "Directory Browse" virtual camera (a folder as a camera, `NCP_GPHOTO2_DIRECTORY`).

#include "backup/MtpBackend.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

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
        const QString path = backup::MtpBackend::stagingPath(u"/cache/mtp"_s, u"device:mtp-abc"_s, u"../DCIM/100/IMG.JPG"_s);
        QCOMPARE(path, u"/cache/mtp/device-mtp-abc/DCIM/100/IMG.JPG"_s);
        QVERIFY(backup::MtpBackend::deviceId(u"Canon"_s, u"123"_s).startsWith(u"device:mtp-"_s));
        QCOMPARE(backup::MtpBackend::deviceId(u"Canon"_s, u"123"_s), backup::MtpBackend::deviceId(u"Canon"_s, u"123"_s));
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
        QVERIFY(backend->download(device, files[0], staged));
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
