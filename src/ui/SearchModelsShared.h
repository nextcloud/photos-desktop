// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Helpers shared by the view models that were in SearchModels.cpp (private to src/ui).

#pragma once

#include "domain/SearchFilter.h"

#include <QJsonDocument>
#include <QList>
#include <QString>

namespace ncp::ui::SearchModelsShared {

using ncp::domain::SearchFilter;

inline QString filtersJson(const QList<SearchFilter> &filters)
{
    return QString::fromUtf8(QJsonDocument(SearchFilter::toJson(filters)).toJson(QJsonDocument::Compact));
}

/// Ratings need the culling tags (Apple §15.2), which the index does not hold yet: such chips are left out.
inline QList<SearchFilter> usable(const QList<SearchFilter> &filters)
{
    QList<SearchFilter> result;
    for (const auto &filter : filters) {
        if (filter.kind != SearchFilter::Kind::Rating)
            result.append(filter);
    }
    return result;
}

} // namespace ncp::ui::SearchModelsShared
