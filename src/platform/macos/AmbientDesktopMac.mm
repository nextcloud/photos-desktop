// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The Mac's ambient parts (development build, SPEC-2026-11-27 §8.8): the desktop picture of every screen with
// NSWorkspace, an IOKit assertion that keeps the display on, and the system's Reduce Motion setting.

#include <QString>

#import <AppKit/AppKit.h>
#import <IOKit/pwr_mgt/IOPMLib.h>

namespace ncp::platform::AmbientMac {

bool setDesktopPicture(const QString &file, QString *error)
{
    @autoreleasepool {
        NSURL *url = [NSURL fileURLWithPath:file.toNSString()];
        NSDictionary *options = @{
            NSWorkspaceDesktopImageScalingKey: @(NSImageScaleProportionallyUpOrDown),
            NSWorkspaceDesktopImageAllowClippingKey: @YES,
        };
        for (NSScreen *screen in NSScreen.screens) {
            NSError *failure = nil;
            if (![NSWorkspace.sharedWorkspace setDesktopImageURL:url forScreen:screen options:options error:&failure]) {
                if (error)
                    *error = QString::fromNSString(failure.localizedDescription);
                return false;
            }
        }
        return true;
    }
}

bool reduceMotion()
{
    @autoreleasepool {
        return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion;
    }
}

quint32 holdDisplay(const QString &reason)
{
    IOPMAssertionID assertion = 0;
    const IOReturn result = IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn,
                                                        (__bridge CFStringRef)reason.toNSString(), &assertion);
    return result == kIOReturnSuccess ? quint32(assertion) : 0;
}

void releaseDisplay(quint32 assertion)
{
    IOPMAssertionRelease(IOPMAssertionID(assertion));
}

} // namespace ncp::platform::AmbientMac
