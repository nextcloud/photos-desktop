// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "QuitGuard.h"

#include <QPointer>

#include <vector>

namespace ncp::core::QuitGuard {

namespace {
struct Entry
{
    QPointer<QObject> owner;
    Reason reason;
};

std::vector<Entry> &entries()
{
    static std::vector<Entry> list;
    return list;
}
} // namespace

void add(QObject *owner, Reason reason)
{
    if (!owner || !reason)
        return;
    // Owners that are gone are dropped here and skipped in `reasons` (a QPointer, no connection to keep alive).
    std::erase_if(entries(), [](const Entry &entry) { return entry.owner.isNull(); });
    entries().push_back({owner, std::move(reason)});
}

QStringList reasons()
{
    QStringList result;
    for (const auto &entry : entries()) {
        if (entry.owner.isNull())
            continue;
        const QString text = entry.reason();
        if (!text.isEmpty())
            result.append(text);
    }
    return result;
}

QString question()
{
    return reasons().join(u' ');
}

} // namespace ncp::core::QuitGuard
