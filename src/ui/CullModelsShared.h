// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Helpers shared by the view models that were in CullModels.cpp (private to src/ui).

#pragma once

#include "model/Model.h"

#include <QList>
#include <QStringList>
#include <QVariant>

namespace ncp::ui::CullModelsShared {

inline QString idKey(const QList<FileId> &ids)
{
    QStringList parts;
    for (const auto id : ids)
        parts << QString::number(id);
    return parts.join(u',');
}

inline QVariantList idList(const QList<FileId> &ids)
{
    QVariantList list;
    for (const auto id : ids)
        list << id;
    return list;
}

} // namespace ncp::ui::CullModelsShared
