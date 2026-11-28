// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// LocalAuthentication for the app lock on the development Mac (SPEC §3.3, §10): Touch ID or the login password
// (`deviceOwnerAuthentication`, so the password always works as the fallback), and the screen-lock notification.

#include "../PlatformAuth.h"

#include <QCoreApplication>
#include <QPointer>

#import <Foundation/Foundation.h>
#import <LocalAuthentication/LocalAuthentication.h>

namespace ncp::platform {

void checkSystemAuthentication(QObject *context, std::function<void(bool)> done)
{
    bool available = false;
    @autoreleasepool {
        LAContext *la = [[LAContext alloc] init];
        NSError *error = nil;
        available = [la canEvaluatePolicy:LAPolicyDeviceOwnerAuthentication error:&error];
    }
    QMetaObject::invokeMethod(context, [done = std::move(done), available] { done(available); }, Qt::QueuedConnection);
}

QString systemAuthenticationName()
{
    @autoreleasepool {
        LAContext *la = [[LAContext alloc] init];
        NSError *error = nil;
        if ([la canEvaluatePolicy:LAPolicyDeviceOwnerAuthenticationWithBiometrics error:&error] &&
            la.biometryType == LABiometryTypeTouchID)
            return QCoreApplication::translate("PlatformAuth", "Touch ID or your password");
    }
    return QCoreApplication::translate("PlatformAuth", "your Mac’s password");
}

void authenticate(const QString &reason, QObject *context, std::function<void(bool, const QString &)> done)
{
    QPointer<QObject> guard(context);
    LAContext *la = [[LAContext alloc] init];
    [la evaluatePolicy:LAPolicyDeviceOwnerAuthentication
       localizedReason:reason.toNSString()
                 reply:^(BOOL success, NSError *error) {
                     const QString message = error ? QString::fromNSString(error.localizedDescription) : QString();
                     const bool granted = success;
                     if (!guard)
                         return;
                     QMetaObject::invokeMethod(
                         guard.data(),
                         [guard, done, granted, message] {
                             if (guard)
                                 done(granted, message);
                         },
                         Qt::QueuedConnection);
                 }];
}

bool watchScreenLock(QObject *context, std::function<void()> onLocked)
{
    QPointer<QObject> guard(context);
    [[NSDistributedNotificationCenter defaultCenter] addObserverForName:@"com.apple.screenIsLocked"
                                                                 object:nil
                                                                  queue:[NSOperationQueue mainQueue]
                                                             usingBlock:^(NSNotification *) {
                                                                 if (guard)
                                                                     onLocked();
                                                             }];
    return true;
}

} // namespace ncp::platform
