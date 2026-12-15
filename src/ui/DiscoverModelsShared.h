// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Helpers shared by the view models that were in DiscoverModels.cpp (private to src/ui).

#pragma once

#include "store/AccountStore.h"
#include "store/Sqlite.h"

#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <initializer_list>
#include <optional>

namespace ncp::ui::DiscoverModelsShared {

/// Re-reads a list model when one of `tables` changed in the session's database.
template <typename Model>
inline void observe(Model *model, QTimer &debounce, std::initializer_list<const char16_t *> tables)
{
    QSet<QString> names;
    for (const auto *table : tables)
        names.insert(QString::fromUtf16(table));
    debounce.setSingleShot(true);
    QObject::connect(&store::ChangeHub::instance(), &store::ChangeHub::tablesChanged, model,
                     [model, &debounce, names](const QString &path, const QSet<QString> &changed) {
                         if (model->session() && path == model->session()->databasePath() && changed.intersects(names))
                             debounce.start(250);
                     });
}

inline QString etagOf(store::AccountStore &store, const std::optional<FileId> &fileId)
{
    if (!fileId)
        return {};
    if (const auto item = store.anyItem(*fileId))
        return item->etag;
    return {};
}

} // namespace ncp::ui::DiscoverModelsShared
