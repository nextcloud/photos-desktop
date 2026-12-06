// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The vocabulary of an account (places, people, tags, albums), loaded off the GUI thread and kept current.

#pragma once

#include "core/Session.h"
#include "domain/NaturalSearch.h"
#include "store/SearchStore.h"

#include <QPointer>
#include <QTimer>

namespace ncp::ui {

/// The vocabulary of an account (places, people, tags, albums), loaded off the GUI thread and kept current.
class VocabularyLoader : public QObject
{
    Q_OBJECT
public:
    explicit VocabularyLoader(QObject *parent = nullptr);
    void setSession(core::Session *session);
    const domain::SearchVocabulary &vocabulary() const { return m_vocabulary; }
    void reload();

Q_SIGNALS:
    void loaded();

private:
    QPointer<core::Session> m_session;
    domain::SearchVocabulary m_vocabulary;
    QTimer m_debounce;
    quint64 m_generation = 0;
};

} // namespace ncp::ui
