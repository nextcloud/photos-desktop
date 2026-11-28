// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Edit presets (EDIT-FORMAT §5): the file as the Apple app writes it, removal markers, the merge rule (the later
// change of each preset wins, to the millisecond) and the built-in looks.

#include "edit/EditPresets.h"

#include <QFile>
#include <QJsonDocument>
#include <QTest>
#include <QTimeZone>

using namespace ncp::edit;

namespace {
QByteArray fixture()
{
    QFile file(QFINDTESTDATA("fixtures/edit-presets.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing fixture edit-presets.json");
    return file.readAll();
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
        // A preset of a newer recipe format is left out; the removal marker stays.
        QCOMPARE(presets->size(), size_t(2));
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
