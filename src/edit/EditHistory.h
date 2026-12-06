// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The editor's undo history (SPEC §7.15): the recipe after each step with the step's name, and where in it the editor
// is. A new step after an undo drops the steps that were undone. A plain value; the editor's view model shows it.

#pragma once

#include "EditRecipe.h"

#include <QStringList>

#include <vector>

namespace ncp::edit {

class EditHistory
{
public:
    /// Starts over: one step, the recipe the editor opened with.
    void reset(const EditRecipe &opened, const QString &label);
    /// Adds `current` as the step after the one the editor is at (later steps go) and moves to it. Nothing when
    /// `current` is that step's recipe; returns whether a step was added.
    bool commit(const EditRecipe &current, const QString &label);
    /// Moves to a step and returns its recipe; nothing (nullptr) when `index` is out of range or the current step.
    const EditRecipe *jumpTo(int index);
    /// Drops the steps after the current one (they can no longer be redone); returns whether there were any.
    bool dropLater();

    int index() const { return m_index; }
    int count() const { return int(m_states.size()); }
    bool canUndo() const { return m_index > 0; }
    bool canRedo() const { return m_index + 1 < count(); }
    /// The steps' names, oldest first.
    QStringList labels() const { return m_labels.mid(0, count()); }
    /// The recipe of a step (`index` must be in range).
    const EditRecipe &state(int index) const { return m_states[size_t(index)]; }

private:
    std::vector<EditRecipe> m_states;
    QStringList m_labels;
    int m_index = 0;
};

} // namespace ncp::edit
