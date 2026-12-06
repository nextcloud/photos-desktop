// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SessionBound.h"

namespace ncp::ui {

void SessionBound::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    sessionAboutToChange();
    m_session = session;
    sessionAssigned();
    emitSessionChanged();
    sessionBound();
}

} // namespace ncp::ui
