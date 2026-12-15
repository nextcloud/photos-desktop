// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditHistory.h"

namespace ncp::edit {

void EditHistory::reset(const EditRecipe &opened, const QString &label)
{
    m_states = {opened};
    m_labels = {label};
    m_index = 0;
}

bool EditHistory::commit(const EditRecipe &current, const QString &label)
{
    if (m_index >= 0 && m_index < count() && current == m_states[size_t(m_index)])
        return false;
    m_states.resize(size_t(m_index) + 1);
    m_labels = m_labels.mid(0, m_index + 1);
    m_states.push_back(current);
    m_labels.append(label);
    m_index = count() - 1;
    return true;
}

const EditRecipe *EditHistory::jumpTo(int index)
{
    if (index < 0 || index >= count() || index == m_index)
        return nullptr;
    m_index = index;
    return &m_states[size_t(index)];
}

bool EditHistory::dropLater()
{
    if (!canRedo())
        return false;
    m_states.resize(size_t(m_index) + 1);
    m_labels = m_labels.mid(0, m_index + 1);
    return true;
}

} // namespace ncp::edit
