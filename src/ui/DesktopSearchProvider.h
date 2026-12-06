// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What the desktop's search finds of the app (SPEC-2026-11-27 §8.6, Apple §7.23 indexing rules): albums, places, smart
// albums and "Search photos for “…”" for KRunner and GNOME Shell on Linux; nothing while the app is locked, nothing
// archived. A no-op on the other platforms.

#pragma once

#include "SessionBound.h"
#include "VocabularyLoader.h"

#include <QQmlEngine>

namespace ncp::platform {
class DesktopSearch;
}

namespace ncp::ui {

class DesktopSearchProvider : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(bool available READ available CONSTANT)

public:
    explicit DesktopSearchProvider(QObject *parent = nullptr);
    bool available() const { return m_available; }

    struct Entry
    {
        QString id;
        QString title;
        QString subtitle;
        QString icon;
        double relevance = 0;
    };
    /// The answers for typed words (also what the automation hook shows).
    QList<Entry> search(const QString &query) const;
    Q_INVOKABLE QStringList searchTitles(const QString &query) const;

Q_SIGNALS:
    void sessionChanged();
    /// A result was chosen: kind "album" (key: album id), "place" (name), "smartAlbum" (id) or "search" (words).
    void activated(const QString &kind, const QString &key, const QString &query);

private:
    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    VocabularyLoader m_vocabulary;
    [[maybe_unused]] platform::DesktopSearch *m_search = nullptr;
    bool m_available = false;
};

} // namespace ncp::ui
