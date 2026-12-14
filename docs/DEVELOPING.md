# Developing Nextcloud Photos for Windows and Linux

The specification is [docs/SPEC.md](SPEC.md) (since 2026-12-03 it follows the code), what is built and how it was
verified is [docs/STATUS.md](STATUS.md); measurements are in [docs/PERFORMANCE.md](PERFORMANCE.md), the
accessibility audit in [docs/ACCESSIBILITY.md](ACCESSIBILITY.md). The Apple app's specification and the server's
wire formats are in [docs/reference](reference).

## Building

Requirements: CMake 3.25+, a C++23 compiler (GCC 12 or later, Clang, MSVC 2022), Qt 6.10+ (Quick, Quick Controls,
Multimedia, Location, Positioning, Svg, ShaderTools, Image Formats), SQLite 3.45+ with FTS5.

Optional; each switches on a part of the app when CMake finds it:

| Library | For |
|---|---|
| QtKeychain (Qt 6) | Passwords in the system's keychain |
| libheif, LibRaw, Exiv2 | HEIC and RAW thumbnails and editing; reading and writing metadata |
| Qt Quick 3D | The travel globe (a flat map without it) |
| Qt WebSockets | Instant notifications through notify_push (polling without it) |
| Qt Print Support | Printing collages and cards |
| Qt D-Bus (Linux) | Portals, KRunner and GNOME Shell search, tray, notifications |
| libgphoto2 (Linux) | Importing from cameras and phones over USB |
| minizip (pkg-config `minizip`: zlib's minizip, or minizip-ng with its compatibility API) | Reading Google Takeout and iCloud exports straight from their ZIP files |
| Qt GUI private headers | The test that compares the GPU editor with the CPU renderer (`test_editgpu`) |

```sh
cmake --preset dev-debug            # or: cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/dev-debug
ctest --test-dir build/dev-debug --output-on-failure
```

Warnings are errors by default (`NCP_WARNINGS_AS_ERRORS`). The `release-all-deps` preset fails when an optional library
or Qt module of the platform is missing (`NCP_REQUIRE_ALL_DEPS`); the release packages are built that way. A build
without the development overrides (`NCP_DEV_OVERRIDES=OFF`, the release packages) does not configure without
QtKeychain: app passwords are only ever kept in the system keychain there. `scripts/check.sh` (macOS, Linux) and
`scripts/check.ps1` (Windows) run the checks CI runs on a build: clang-format on the changed lines, the build,
clang-tidy on changed files, the qmllint ratchet, the unit tests, REUSE. Their last lines say which steps ran and which
were skipped for a missing tool. The `asan` preset builds and tests with AddressSanitizer and
UndefinedBehaviorSanitizer. See [docs/TESTING.md](TESTING.md).

- **Linux (Ubuntu 26.04):**
  ```sh
  sudo apt install cmake ninja-build g++ qt6-base-dev qt6-base-private-dev qt6-declarative-dev qt6-multimedia-dev \
    qt6-location-dev qt6-positioning-dev qt6-svg-dev qt6-shadertools-dev qt6-quick3d-dev qt6-websockets-dev \
    qt6-tools-dev qt6-l10n-tools qt6-image-formats-plugins qt6-location-plugins qml6-module-qtquick-controls \
    qml6-module-qtquick-dialogs qml6-module-qtquick-layouts qml6-module-qtquick-shapes qml6-module-qtquick-effects \
    qml6-module-qtlocation qml6-module-qtpositioning qml6-module-qtmultimedia qml6-module-qtquick3d \
    qtkeychain-qt6-dev libsqlite3-dev libheif-dev libraw-dev libexiv2-dev libgphoto2-dev libminizip-dev
  ```
  `qt6-location-plugins` brings the plugin for the map tiles; without it the Places map stays empty.
- **macOS (development only; Mac users get the [Apple app](https://github.com/nextcloud/photos-apple)):**
  `brew install qtbase qtdeclarative qtmultimedia qtlocation qtpositioning qtimageformats qtshadertools qtsvg qttools
  qtquick3d qtwebsockets libheif libraw exiv2 libgphoto2 minizip qtkeychain pkgconf ninja`, then configure with
  `-DCMAKE_PREFIX_PATH=$(brew --prefix)`.
- **Windows:** Qt for MSVC 2022 and vcpkg; configure with the vcpkg toolchain file. `vcpkg.json` names the libraries
  and pins their versions: vcpkg installs SQLite while CMake configures, and with
  `-DVCPKG_MANIFEST_FEATURES=release-libs` also libheif, LibRaw, Exiv2 and minizip. See `.github/workflows/build.yml`
  and, for the packages, `.github/workflows/release.yml`.

CI builds Linux, macOS and Windows (MSVC) with warnings as errors, runs the unit tests on each and starts the built app
once (`--self-test`) — on Windows also on a real desktop session, plus an installed-app job that updates itself to a
newer MSI. A lint job checks the format and runs clang-tidy, a Linux job runs the tests under the sanitizers, and
REUSE is checked.
The release workflow runs the same tests, builds the MSI, MSIX, portable zip, AppImage and Flatpak, starts each of
them once (`--self-test`), writes `SHA256SUMS`, attests the files' provenance and drafts the GitHub release
([docs/RELEASE-CHECKLIST.md](RELEASE-CHECKLIST.md)).

## Running without a browser login

Debug builds sign in from an environment variable (for screenshots and tests); `NCP_PROFILE` gives an instance its own
data folder:

```sh
NCP_PROFILE=test PHOTOS_DEBUG_LOGIN='nc://login/server:http://localhost:8080&user:admin&password:<app password>' ./build/src/app/nextcloud-photos
```

A running debug build also takes automation commands from a second launch, e.g.
`nextcloud-photos --automation "navigate albums"` or `--automation "screenshot /tmp/shot.png"` (the commands are in
`src/ui/qml/Automation.qml` and `OverlaysAutomation.qml`; release builds answer only when started with `NCP_AUTOMATION=1`).
`NCP_LOOK=windows|kde|gnome` forces a look and `NCP_COLOR_SCHEME=dark` dark mode. The README's screenshots and clips were taken this way, under Xvfb on Linux.
