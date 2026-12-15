// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The editor's undo history (SPEC §7.15): steps, undo and redo, a new step after an undo, dropping the undone steps.

#include "edit/EditHistory.h"

#include <QTest>

using namespace ncp::edit;
using namespace Qt::StringLiterals;

static EditRecipe recipe(double exposure)
{
    EditRecipe r;
    r.edits.adjustments.exposure = exposure;
    return r;
}

class TestEditHistory : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void startsWithTheOpenedRecipe()
    {
        EditHistory history;
        history.reset(recipe(0), u"Original"_s);
        QCOMPARE(history.count(), 1);
        QCOMPARE(history.index(), 0);
        QCOMPARE(history.labels(), QStringList{u"Original"_s});
        QVERIFY(!history.canUndo());
        QVERIFY(!history.canRedo());
        // Nowhere to go.
        QVERIFY(!history.jumpTo(-1));
        QVERIFY(!history.jumpTo(0));
        QVERIFY(!history.jumpTo(1));
        QVERIFY(!history.dropLater());
    }

    void commitAddsAStepOnlyWhenTheRecipeChanged()
    {
        EditHistory history;
        history.reset(recipe(0), u"Original"_s);
        QVERIFY(!history.commit(recipe(0), u"Exposure"_s)); // a slider let go where it was
        QCOMPARE(history.count(), 1);
        QVERIFY(history.commit(recipe(0.5), u"Exposure"_s));
        QVERIFY(!history.commit(recipe(0.5), u"Exposure"_s));
        QVERIFY(history.commit(recipe(1), u"Exposure"_s));
        QCOMPARE(history.count(), 3);
        QCOMPARE(history.index(), 2);
        QCOMPARE(history.labels(), (QStringList{u"Original"_s, u"Exposure"_s, u"Exposure"_s}));
        QVERIFY(history.canUndo());
        QVERIFY(!history.canRedo());
        QCOMPARE(history.state(1), recipe(0.5));
    }

    void undoRedoAndJump()
    {
        EditHistory history;
        history.reset(recipe(0), u"Original"_s);
        history.commit(recipe(1), u"A"_s);
        history.commit(recipe(2), u"B"_s);
        history.commit(recipe(3), u"C"_s);
        // Undo.
        const EditRecipe *state = history.jumpTo(history.index() - 1);
        QVERIFY(state);
        QCOMPARE(*state, recipe(2));
        QCOMPARE(history.index(), 2);
        QVERIFY(history.canUndo() && history.canRedo());
        QCOMPARE(history.count(), 4); // the undone step stays for redo
        // A click in the history list.
        state = history.jumpTo(0);
        QVERIFY(state);
        QCOMPARE(*state, recipe(0));
        QVERIFY(!history.canUndo());
        // Redo.
        state = history.jumpTo(history.index() + 1);
        QVERIFY(state);
        QCOMPARE(*state, recipe(1));
        QCOMPARE(history.index(), 1);
    }

    void aNewStepAfterUndoDropsTheUndoneOnes()
    {
        EditHistory history;
        history.reset(recipe(0), u"Opened"_s);
        history.commit(recipe(1), u"A"_s);
        history.commit(recipe(2), u"B"_s);
        history.commit(recipe(3), u"C"_s);
        history.jumpTo(1);
        // Back at a step's own recipe: still nothing to add, redo stays.
        QVERIFY(!history.commit(recipe(1), u"A again"_s));
        QCOMPARE(history.count(), 4);
        QVERIFY(history.commit(recipe(9), u"D"_s));
        QCOMPARE(history.labels(), (QStringList{u"Opened"_s, u"A"_s, u"D"_s}));
        QCOMPARE(history.index(), 2);
        QVERIFY(!history.canRedo());
        QCOMPARE(history.state(2), recipe(9));
    }

    void dropLaterForgetsRedo()
    {
        EditHistory history;
        history.reset(recipe(0), u"Opened"_s);
        history.commit(recipe(1), u"A"_s);
        history.commit(recipe(2), u"B"_s);
        history.jumpTo(1);
        QVERIFY(history.dropLater());
        QCOMPARE(history.count(), 2);
        QCOMPARE(history.labels(), (QStringList{u"Opened"_s, u"A"_s}));
        QVERIFY(!history.canRedo());
        QVERIFY(!history.jumpTo(2));
        // Opening another photo starts over.
        history.reset(recipe(5), u"Opened"_s);
        QCOMPARE(history.count(), 1);
        QCOMPARE(history.index(), 0);
        QCOMPARE(history.state(0), recipe(5));
    }
};

QTEST_GUILESS_MAIN(TestEditHistory)
#include "test_edit_history.moc"
