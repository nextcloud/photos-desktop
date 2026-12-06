// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Readers.h"

#include <QHash>
#include <QThreadStorage>

#include <memory>

namespace ncp::store {

AccountStore &threadReader(const QString &databasePath)
{
    static QThreadStorage<QHash<QString, std::shared_ptr<AccountStore>>> storage;
    auto &readers = storage.localData();
    auto found = readers.value(databasePath);
    if (!found) {
        found = std::make_shared<AccountStore>(databasePath, Database::Mode::ReadOnly);
        readers.insert(databasePath, found);
    }
    return *found;
}

} // namespace ncp::store
