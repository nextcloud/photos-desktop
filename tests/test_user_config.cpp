// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Photos user config the app writes back (SPEC §4.7, TL-7): values as the server's config API validates them
// (photos-server-api.md §2.2).

#include "core/Session.h"

#include <QTest>

using namespace ncp;
using namespace Qt::StringLiterals;

class TestUserConfig : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void values()
    {
        using core::Session;
        QCOMPARE(Session::userConfigValue(u"photosSourceFolders"_s, {u"/Photos"_s, u"/Camera/"_s, u"/Photos"_s}),
                 u"[\"/Photos\",\"/Camera\"]"_s); // a JSON list, no trailing slash, no duplicates
        QCOMPARE(Session::userConfigValue(u"photosSourceFolders"_s, {u"/"_s}), u"[\"/\"]"_s);
        QCOMPARE(Session::userConfigValue(u"photosLocation"_s, {u" /Pictures/Uploads "_s}), u"/Pictures/Uploads"_s);
        // Refused by the server: relative, "..", none.
        QCOMPARE(Session::userConfigValue(u"photosLocation"_s, {u"Pictures"_s}), QString());
        QCOMPARE(Session::userConfigValue(u"photosSourceFolders"_s, {u"/Photos"_s, u"/a/../b"_s}), QString());
        QCOMPARE(Session::userConfigValue(u"photosSourceFolders"_s, {}), QString());
        // A folder named like "..x" is fine.
        QCOMPARE(Session::userConfigValue(u"photosLocation"_s, {u"/..x"_s}), u"/..x"_s);
    }
};

QTEST_GUILESS_MAIN(TestUserConfig)
#include "test_user_config.moc"
