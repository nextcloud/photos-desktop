// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VocabularyLoader.h"

#include "store/Readers.h"
#include "store/SearchStore.h"
#include "store/Sqlite.h"

#include <QLoggingCategory>
#include <QtConcurrent/QtConcurrentRun>

Q_LOGGING_CATEGORY(lcSearchUi, "ncp.ui.search")

using namespace Qt::StringLiterals;
using ncp::domain::SearchFilter;

namespace ncp::ui {

VocabularyLoader::VocabularyLoader(QObject *parent) : QObject(parent)
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(1500);
    connect(&m_debounce, &QTimer::timeout, this, &VocabularyLoader::reload);
    connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, this,
            [this](const QString &path, const QSet<QString> &tables) {
                static const QSet<QString> watched{u"album"_s, u"place"_s, u"person"_s, u"tag"_s};
                if (m_session && path == m_session->databasePath() && tables.intersects(watched))
                    m_debounce.start();
            });
}

void VocabularyLoader::setSession(core::Session *session)
{
    m_session = session;
    m_vocabulary = {};
    reload();
}

void VocabularyLoader::reload()
{
    if (!m_session)
        return;
    const QString path = m_session->databasePath();
    const auto generation = ++m_generation;
    QtConcurrent::run([path] {
        try {
            return store::Discover::vocabulary(store::threadReader(path).db());
        } catch (const store::SqlError &error) {
            qCWarning(lcSearchUi) << "vocabulary:" << error.message();
            return domain::SearchVocabulary{};
        }
    }).then(this, [this, generation](domain::SearchVocabulary vocabulary) {
        if (generation != m_generation)
            return;
        m_vocabulary = std::move(vocabulary);
        Q_EMIT loaded();
    });
}

} // namespace ncp::ui
