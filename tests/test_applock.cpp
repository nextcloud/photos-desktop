// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The app lock rules and the PIN hash (SPEC §10). The state rules follow photos-apple: PhotosCore/AppLock.swift.

#include "core/PinHash.h"
#include "domain/AppLockPolicy.h"

#include <QCoreApplication>
#include <QTest>

using namespace ncp;
using namespace ncp::domain;
using namespace Qt::StringLiterals;

class TestAppLock : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void startsLockedWhenOn()
    {
        QVERIFY(AppLockState({true, 60}).requiresUnlock());
        QVERIFY(!AppLockState({false, 60}).requiresUnlock());
    }

    void locksAfterTheTimeoutAway()
    {
        AppLockState lock({true, 60});
        lock.unlocked();
        lock.didGoAway(1000);
        lock.didComeBack(1030);
        QVERIFY(!lock.isLocked());
        lock.didGoAway(2000);
        lock.didComeBack(2060);
        QVERIFY(lock.isLocked());
    }

    void immediatelyLocksWhenGoingAway()
    {
        AppLockState lock({true, 0});
        lock.unlocked();
        lock.didGoAway(10);
        QVERIFY(lock.isLocked());
    }

    void theAuthenticationPromptIsNotAway()
    {
        AppLockState lock({true, 0});
        lock.unlocked();
        lock.didGoAway(10, true);
        QVERIFY(!lock.isLocked());
    }

    void switchingOffEndsALockOnDoesNotLock()
    {
        AppLockState lock({false, 60});
        lock.setSettings({true, 60});
        QVERIFY(!lock.isLocked());
        lock.lock();
        QVERIFY(lock.requiresUnlock());
        lock.setSettings({false, 60});
        QVERIFY(!lock.isLocked());
    }

    void screenLock()
    {
        AppLockState lock({true, 900});
        lock.unlocked();
        lock.screenLocked(false);
        QVERIFY(!lock.isLocked());
        lock.screenLocked(true);
        QVERIFY(lock.isLocked());
    }

    void awayWhenHiddenInTheTrayOrMinimised()
    {
        QVERIFY(!isAppAway(false, 1, 0));
        QVERIFY(!isAppAway(false, 2, 1));
        QVERIFY(isAppAway(false, 2, 2));
        // Closed to the tray: no window is shown.
        QVERIFY(isAppAway(false, 0, 0));
        QVERIFY(isAppAway(true, 1, 0));
    }

    void pinRules()
    {
        QVERIFY(!AppLockPin::isAcceptable(u"12345"_s));
        QVERIFY(AppLockPin::isAcceptable(u"123456"_s));
        QVERIFY(AppLockPin::isAcceptable(u"correct horse"_s));
        QCOMPARE(AppLockPin::lockoutSeconds(4), 0);
        QCOMPARE(AppLockPin::lockoutSeconds(5), 30);
        QCOMPARE(AppLockPin::lockoutSeconds(6), 60);
        QCOMPARE(AppLockPin::lockoutSeconds(9), 3600);
        QCOMPARE(AppLockPin::lockoutSeconds(50), 3600);
    }

    void pinHashVerifies()
    {
        // Few iterations to keep the test fast; the app uses PinHash::defaultIterations.
        const QString stored = core::PinHash::make(u"424242"_s, 1000);
        QVERIFY(stored.startsWith(u"pbkdf2-sha256$1000$"_s));
        QVERIFY(core::PinHash::verify(u"424242"_s, stored));
        QVERIFY(!core::PinHash::verify(u"424243"_s, stored));
        QVERIFY(!core::PinHash::verify(u"424242"_s, u"garbage"_s));
        // A new salt each time.
        QVERIFY(core::PinHash::make(u"424242"_s, 1000) != stored);
        // Known PBKDF2-HMAC-SHA256 vector (RFC 7914 §11): "passwd", salt "salt", 1 iteration, 64 bytes.
        QCOMPARE(core::PinHash::derive("passwd", "salt", 1, 64).toHex().left(32), QByteArray("55ac046e56e3089fec1691c22544b605"));
    }
};

QTEST_GUILESS_MAIN(TestAppLock)
#include "test_applock.moc"
