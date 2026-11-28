// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "SmartAlbumStore.h"

#include "domain/SearchFilter.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>

using namespace Qt::StringLiterals;

namespace ncp::store::SmartAlbums {

void migrate10(Database &db)
{
    db.exec(u"ALTER TABLE insightsExif ADD COLUMN make TEXT"_s);
    db.exec(u"ALTER TABLE insightsExif ADD COLUMN model TEXT"_s);
    // The facts read before had no make and model: read the photos with a camera again (the others have nothing).
    db.exec(u"UPDATE insightsExif SET etag = '' WHERE camera IS NOT NULL"_s);
}

std::vector<domain::SmartAlbumRow> rows(Database &db)
{
    std::vector<domain::SmartAlbumRow> result;
    auto s = db.prepare(u"SELECT id, name, filters, rules FROM smartAlbum ORDER BY createdAt, id"_s);
    while (s.step()) {
        domain::SmartAlbumRow row{s.text(0), s.text(1), {}};
        const QString rules = s.isNull(3) ? QString() : s.text(3);
        if (domain::SmartRule::isRuleJson(rules)) {
            row.rule = rules;
        } else {
            const auto filters = domain::SearchFilter::listFromJson(QJsonDocument::fromJson(s.text(2).toUtf8()).array());
            row.rule = domain::SmartRule::fromSearchFilters(filters).toJsonString();
        }
        result.push_back(row);
    }
    return result;
}

void apply(Database &db, const domain::SmartAlbumSyncing::Changes &changes)
{
    if (changes.isEmpty())
        return;
    db.transaction([&] {
        for (const auto &record : changes.upserts) {
            const QString rule = record.smartRule().toJsonString();
            const bool exists = db.scalar(u"SELECT count(*) FROM smartAlbum WHERE id = ?"_s, {record.id}).value_or(0).toInt() > 0;
            if (exists)
                db.run(u"UPDATE smartAlbum SET name = ?, rules = ? WHERE id = ?"_s, {record.name, rule, record.id});
            else
                db.run(u"INSERT INTO smartAlbum(id, name, filters, createdAt, rules) VALUES (?, ?, '[]', ?, ?)"_s,
                       {record.id, record.name, double(QDateTime::currentMSecsSinceEpoch()) / 1000.0, rule});
        }
        for (const auto &id : changes.removals)
            db.run(u"DELETE FROM smartAlbum WHERE id = ?"_s, {id});
    });
}

} // namespace ncp::store::SmartAlbums
