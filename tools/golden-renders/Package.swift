// swift-tools-version: 6.2
// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import Foundation
import PackageDescription

// Renders the golden images of tests/fixtures/edit-golden with the Apple app's own renderer (SPEC §7.3). Needs a Mac
// with Xcode and a checkout of nextcloud/photos-apple; PHOTOS_APPLE points at it (default: the sibling checkout used on
// the development Mac). See README.md.
let apple = Context.environment["PHOTOS_APPLE"]
    ?? (NSHomeDirectory() + "/Documents/Nextcloud/photos-ios")

let package = Package(
    name: "GoldenRenders",
    platforms: [.macOS("27.0")],
    dependencies: [
        .package(name: "PhotosKit", path: apple + "/Packages/PhotosKit")
    ],
    targets: [
        .executableTarget(
            name: "golden-renders",
            dependencies: [.product(name: "PhotosMedia", package: "PhotosKit")],
            path: "Sources/GoldenRenders")
    ]
)
