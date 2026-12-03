// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Golden renders (SPEC §7.15): the CPU reference renderer against renders the Apple app made of the same pictures and
// recipes (tests/fixtures/edit-golden, regenerated with tools/golden-renders). Per image the mean CIEDE2000 difference
// must be ≤ 1.0 and the largest ≤ 3.0. A case may raise the largest ("maxLimit", with its "reason" in cases.json) where
// a Core Image filter is approximated and a few pixels differ more. Cases marked "informational" (the fill of removed
// objects and auto-enhance, which the format leaves to each platform) are measured and printed but not held to limits.
//
// NCP_GOLDEN_DUMP=<folder> writes our renders and a difference map (white = ΔE 6 or more) per case for looking at.

#include "edit/EditColor.h"
#include "edit/EditRecipe.h"
#include "edit/EditRenderer.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QTest>

using namespace ncp::edit;

namespace {

QString fixtures()
{
    return QFINDTESTDATA("fixtures/edit-golden");
}

QJsonArray cases()
{
    QFile file(fixtures() + QStringLiteral("/cases.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixtures/edit-golden/cases.json");
    return QJsonDocument::fromJson(file.readAll()).object().value(u"cases").toArray();
}

EditRecipe recipeOf(const QJsonObject &entry)
{
    QJsonObject json = entry.value(u"recipe").toObject();
    json.insert(u"format", EditRecipe::format);
    if (!json.contains(u"version"))
        json.insert(u"version", 2);
    const auto parsed = EditRecipe::parse(json);
    if (!parsed.recipe)
        qFatal("case %s: not a recipe", qPrintable(entry.value(u"name").toString()));
    return *parsed.recipe;
}

/// Partly covered edge pixels (straighten) compared as the Apple render stores them: over black.
QImage overBlack(const QImage &image)
{
    if (!image.hasAlphaChannel())
        return image;
    QImage result(image.size(), QImage::Format_RGBX8888);
    result.fill(Qt::black);
    QPainter painter(&result);
    painter.drawImage(0, 0, image);
    return result;
}

} // namespace

class TestEditGolden : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void deltaE2000_data();
    void deltaE2000();
    void golden_data();
    void golden();
    void cleanupTestCase();

private:
    struct Row
    {
        QString name;
        ImageDifference difference;
        bool informational = false;
        double maxLimit = 3.0;
    };
    QList<Row> m_rows;
};

void TestEditGolden::deltaE2000_data()
{
    // Reference pairs from Sharma, Wu and Dalal, "The CIEDE2000 Color-Difference Formula" (2005), table 1.
    QTest::addColumn<double>("l1");
    QTest::addColumn<double>("a1");
    QTest::addColumn<double>("b1");
    QTest::addColumn<double>("l2");
    QTest::addColumn<double>("a2");
    QTest::addColumn<double>("b2");
    QTest::addColumn<double>("expected");
    QTest::newRow("1") << 50.0 << 2.6772 << -79.7751 << 50.0 << 0.0 << -82.7485 << 2.0425;
    QTest::newRow("7") << 50.0 << 0.0 << 0.0 << 50.0 << -1.0 << 2.0 << 2.3669;
    QTest::newRow("17") << 50.0 << 2.5 << 0.0 << 73.0 << 25.0 << -18.0 << 27.1492;
    QTest::newRow("25") << 60.2574 << -34.0099 << 36.2677 << 60.4626 << -34.1751 << 39.4387 << 1.2644;
    QTest::newRow("34") << 22.7233 << 20.0904 << -46.6940 << 23.0331 << 14.9730 << -42.5619 << 2.0373;
}

void TestEditGolden::deltaE2000()
{
    QFETCH(double, l1);
    QFETCH(double, a1);
    QFETCH(double, b1);
    QFETCH(double, l2);
    QFETCH(double, a2);
    QFETCH(double, b2);
    QFETCH(double, expected);
    QVERIFY(std::abs(ciede2000({l1, a1, b1}, {l2, a2, b2}) - expected) < 1e-4);
}

void TestEditGolden::golden_data()
{
    QTest::addColumn<QJsonObject>("entry");
    for (const auto &value : cases()) {
        const auto entry = value.toObject();
        QTest::newRow(qPrintable(entry.value(u"name").toString())) << entry;
    }
}

void TestEditGolden::golden()
{
    QFETCH(QJsonObject, entry);
    const QString name = entry.value(u"name").toString();
    const QImage input(fixtures() + QStringLiteral("/input/") + entry.value(u"image").toString() + QStringLiteral(".png"));
    const QImage expected(fixtures() + QStringLiteral("/apple/") + name + QStringLiteral(".png"));
    QVERIFY(!input.isNull());
    QVERIFY(!expected.isNull());
    const EditRecipe recipe = recipeOf(entry);
    const QImage ours = overBlack(EditRenderer::render(input, recipe));
    QCOMPARE(ours.size(), expected.size());
    const ImageDifference difference = compareImages(ours, expected);
    const bool informational = entry.contains(u"informational");
    m_rows.append({name, difference, informational, entry.value(u"maxLimit").toDouble(3.0)});

    if (const QByteArray dump = qgetenv("NCP_GOLDEN_DUMP"); !dump.isEmpty()) {
        QDir().mkpath(QString::fromLocal8Bit(dump));
        ours.save(QString::fromLocal8Bit(dump) + u'/' + name + QStringLiteral(".png"));
        differenceMap(ours, expected, 6.0).save(QString::fromLocal8Bit(dump) + u'/' + name + QStringLiteral("-diff.png"));
    }
    if (informational)
        return;
    QVERIFY2(difference.mean <= 1.0, qPrintable(QStringLiteral("mean ΔE %1 > 1.0").arg(difference.mean, 0, 'f', 3)));
    const double maxLimit = entry.value(u"maxLimit").toDouble(3.0);
    QVERIFY2(difference.max <= maxLimit,
             qPrintable(QStringLiteral("max ΔE %1 > %2").arg(difference.max, 0, 'f', 3).arg(maxLimit, 0, 'f', 1)));
}

void TestEditGolden::cleanupTestCase()
{
    // The table the report quotes: every case with its mean, 99th percentile and largest difference.
    qInfo("%-34s %8s %8s %8s", "case", "mean", "p99", "max");
    for (const auto &row : m_rows) {
        qInfo("%-34s %8.3f %8.3f %8.3f%s", qPrintable(row.name), row.difference.mean, row.difference.p99, row.difference.max,
              row.informational ? "  (informational)"
              : row.difference.mean > 1.0 || row.difference.max > row.maxLimit
                  ? "  FAIL"
                  : (row.maxLimit > 3.0 ? qPrintable(QStringLiteral("  (max limit %1)").arg(row.maxLimit, 0, 'f', 1)) : ""));
    }
}

QTEST_GUILESS_MAIN(TestEditGolden)
#include "test_editgolden.moc"
