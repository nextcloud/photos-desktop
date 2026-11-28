# Nextcloud Photos for Windows and Linux

A native photo app for the photos and videos in your Nextcloud, written in C++ and Qt Quick. It does what the Photos
web app does and what the [Nextcloud Photos app for Apple platforms](https://github.com/nextcloud/photos-apple) adds,
and fits into Windows 11, KDE Plasma and GNOME with each platform's own look.

> **Status:** early development. What works and what is still missing is listed in [docs/STATUS.md](docs/STATUS.md);
> the target is described in [docs/SPEC.md](docs/SPEC.md).

## Building

Requirements: CMake 3.25+, a C++23 compiler, Qt 6.10+ (Quick, Quick Controls, Multimedia, Location, Positioning,
Svg, ShaderTools, Image Formats), SQLite 3.45+ with FTS5. Optional: QtKeychain (Qt 6), libheif, LibRaw, Exiv2,
minizip (pkg-config `minizip`: zlib's minizip or minizip-ng with its compatibility API; Import Library… reads ZIP parts
of Google Takeout and iCloud Photos exports in place with it, without it only unpacked exports can be imported).

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

- **Linux (Ubuntu 26.04):** `sudo apt install qt6-base-dev qt6-declarative-dev qt6-multimedia-dev qt6-location-dev
  qt6-positioning-dev qt6-svg-dev qt6-image-formats-plugins qt6-shadertools-dev qt6-tools-dev qt6-l10n-tools
  qtkeychain-qt6-dev libsqlite3-dev libheif-dev libraw-dev libexiv2-dev libminizip-dev ninja-build`
- **macOS (development only):** `brew install qtbase qtdeclarative qtmultimedia qtlocation qtpositioning
  qtimageformats qtshadertools qtsvg qttools libheif libraw exiv2 minizip qtkeychain pkgconf ninja`, then configure with
  `-DCMAKE_PREFIX_PATH=$(brew --prefix)`.
- **Windows:** Qt for MSVC 2022 and `vcpkg install "sqlite3[fts5]:x64-windows"` (optionally `minizip`, for ZIP parts in
  Import Library…); configure with the vcpkg toolchain file. See `.github/workflows/build.yml`.

## Running without a browser login

Debug builds sign in from an environment variable (for screenshots and tests):

```sh
PHOTOS_DEBUG_LOGIN='nc://login/server:http://localhost:8080&user:admin&password:<app password>' ./build/src/app/nextcloud-photos
```

A running debug build also takes automation commands from a second launch, e.g.
`nextcloud-photos --automation "navigate albums"` or `--automation "screenshot /tmp/shot.png"` (see `automation()` in
`src/ui/qml/Main.qml`).

## Licence

GPL-2.0-or-later. The Nextcloud logo and app icon are trademarks of Nextcloud GmbH (`LICENSES/`).
