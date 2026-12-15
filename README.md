<p align="center">
  <img src="resources/icons/app-icon-256.png" width="128" height="128" alt="The Nextcloud Photos app icon: a white mountain and sun on a blue rounded square">
</p>

<h1 align="center">Nextcloud Photos for Windows and Linux</h1>

<p align="center">
  <b>All your photos and videos, on the Nextcloud you trust, in a fast native app for your PC.</b><br>
  Windows 11 · KDE Plasma · GNOME
</p>

<p align="center">
  <img src="docs/screenshots/linux-gnome-library.jpg" width="860" alt="The Library on GNOME: a sidebar with Library, Favorites, Memories, People, Places, Travel and the albums; memories as cards at the top, below them the photos of January 2025 in Lisbon, November 2024 in Amsterdam and October 2024 in Seoul and Tokyo">
</p>

Nextcloud Photos is a desktop app for the photos and videos in your Nextcloud. It does what the Photos web app does,
what the [Nextcloud Photos app for iPhone, iPad and Mac](https://github.com/nextcloud/photos-apple) adds, and what a PC
is for: backing up folders, memory cards, cameras and phones, importing whole libraries from other services, and
fitting into Explorer, Dolphin and Files. It is written in C++ and Qt Quick, takes the look of Windows 11, KDE Plasma
or GNOME, works with the Photos app that comes with your Nextcloud, and needs no changes on your server.

> **Status: alpha.** Most of the app is built and runs on Linux and macOS every day during development. On Windows it
> is built, installed and tested automatically on a Windows desktop in CI, but nobody has used it on a real PC yet.
> What works, how it was checked and what is still missing is listed in [docs/STATUS.md](docs/STATUS.md).

The screenshots show the real app on Linux, signed in to a test server with sample photos from Wikimedia Commons.
Windows screenshots will follow once the app has been run on a Windows PC.

<table>
  <tr>
    <td><img src="docs/screenshots/linux-kde-library.jpg" width="420" alt="The Library on KDE Plasma: Breeze controls and icons, a menu bar with File, Edit, Image, View, Go, Settings and Help, and the photos grouped by month"></td>
    <td><img src="docs/screenshots/linux-gnome-dark-years.jpg" width="420" alt="The Library on GNOME in dark mode, zoomed out to years: 2024, 2023, 2022, 2021 and 2020, each with all its photos as small tiles"></td>
  </tr>
  <tr>
    <td align="center">KDE Plasma: Breeze and a menu bar</td>
    <td align="center">GNOME, dark, zoomed out to years</td>
  </tr>
</table>

## Download

Alpha builds come from the [release workflow](.github/workflows/release.yml) and are published on the
[Releases](https://github.com/nextcloud/photos-desktop/releases) page (the first one, 0.1.0-alpha.1, is being prepared).
They are **not signed yet** and meant for testing: use a test account or a library you have a backup of.

| System | Package | Notes |
|---|---|---|
| Windows (x64) | `NextcloudPhotos-<version>-x64.msi` | Installs per user, with Send to, Explorer commands and the screensaver. Not signed: SmartScreen warns ("More info" → "Run anyway"). |
| Windows (x64), no install | `NextcloudPhotos-<version>-windows-x64-portable.zip` | Unpack and run `nextcloud-photos.exe`. |
| Linux (x86_64) | `Nextcloud_Photos-<version>-x86_64.AppImage` | glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36 and later). `chmod +x` and run. |
| Linux (x86_64), Flatpak | `NextcloudPhotos-<version>-x86_64.flatpak` | Needs the KDE 6.10 runtime from Flathub: `flatpak install --user ./NextcloudPhotos-<version>-x86_64.flatpak` |

Each release has a `SHA256SUMS` file, and the files carry a build provenance attestation
(`gh attestation verify <file> --repo nextcloud/photos-desktop` shows the workflow run and commit that built them).

An MSIX package (Windows 11 context menu, share target) is built too, but Windows only installs it once it is signed.
Code signing, the Microsoft Store, Flathub and ARM builds are not done yet. The MSI and the AppImage look for new
versions on GitHub and offer to update; the AppImage also works with AppImageUpdate.

## Your whole library, instantly

The library is indexed on your PC, so it opens and scrolls without waiting for the server, also offline. Zoom from big
tiles to days, months and years with Ctrl and the mouse wheel, a touchpad pinch or Ctrl + plus and minus; select with
a rubber band, Ctrl- and Shift-click or the keyboard. HEIC and RAW photos get thumbnails made on the PC when the server
has none, videos stream as you watch them, and Live Photos play their motion in the viewer. A library of 100,000
photos starts in under a second on our development machines ([docs/PERFORMANCE.md](docs/PERFORMANCE.md)).

The viewer puts the photo first: zoom, the next and previous photo with the arrow keys, full screen (F11) and an info
panel with the date, place, file and folder. F5 shows an album or a memory as a full-screen slideshow.

<p align="center">
  <img src="docs/screenshots/linux-gnome-viewer.jpg" width="860" alt="A photo of the Basilica of Santa Maria degli Angeli in Rome in the viewer, with the info panel beside it: date, place with coordinates, file name, size and folder">
</p>

## Memories that tell a story

On this day, your trips and your years come together as memories. Play one and it becomes a film: a title card, slow
moves across each photo, cross-fades, video clips and Live Photos, and map flights between the stops of a trip. Pick a
style and music (or your own song, cut to its beat) and export the film as an MP4 video. **Year in Review** turns each
year into cards and a film; **Through the Years** shows one person over the years; a **Photo of the Day** waits on the
Memories page.

<table>
  <tr>
    <td><img src="docs/screenshots/linux-gnome-memory.jpg" width="420" alt="The memory “Lisbon, 13 Jan 2025” with twelve photos: murals, a church, a fountain, a café with tiled walls"></td>
    <td><img src="docs/screenshots/linux-gnome-film.jpg" width="420" alt="The memory film of Lisbon at its title card: “Lisbon, 13 Jan 2025” over a street with a yellow church and people walking"></td>
  </tr>
  <tr>
    <td align="center">A memory</td>
    <td align="center">…and its film</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/linux-gnome-year-in-review.jpg" width="420" alt="Year in Review 2025: the first card, “Your year in photos”, with nine photos and “2025 – 31 photos, 1 video”"></td>
    <td><img src="docs/screenshots/linux-gnome-people.jpg" width="420" alt="People: John Glenn, Alan Bean and Neil Armstrong with their number of photos, and an unnamed face with “Add name”"></td>
  </tr>
  <tr>
    <td align="center">Year in Review</td>
    <td align="center">People, from the Recognize app</td>
  </tr>
</table>

## Everywhere you've been

**Places** shows your photos on an OpenStreetMap map, grouped as you zoom; switch to a grid of places at any time. The
**travel globe** draws your trips on a 3D globe, with the distance and the photos of each trip. **Then and Now** finds
the spots you have photographed in different years, shows them side by side and makes a time-lapse video of them.
**People** and faces appear when your server runs [Recognize](https://apps.nextcloud.com/apps/recognize): name them,
open all photos of a person, or play their film.

<table>
  <tr>
    <td><img src="docs/screenshots/linux-gnome-places.jpg" width="420" alt="Places: a world map with photo clusters over Europe, the Americas, Africa, Asia and New Zealand, each with a count"></td>
    <td><img src="docs/screenshots/linux-gnome-travel.jpg" width="420" alt="The travel globe centred on Mexico, with flight paths to the United States, and the list of trips with photos, dates and distances beside it"></td>
  </tr>
  <tr>
    <td align="center">Places</td>
    <td align="center">The travel globe</td>
  </tr>
</table>

<p align="center">
  <img src="docs/screenshots/linux-gnome-dark-then-and-now.jpg" width="860" alt="Then and Now in dark mode: pairs of photos of the same place years apart – Edinburgh 2009 and 2026, Queenstown 2011 and 2025, Rome 2010 and 2025, Lisbon 2012 and 2025, Prague 2019 and 2026">
</p>

## Albums, sharing and smart albums

Create albums, set their cover, add photos from the grid or by dropping files on them, and share them with other
users or with anyone through a public link; albums others share with you are in **Shared**. A public album link opens
in a window of its own, without an account. **Smart albums** fill themselves from rules (dates, places, people,
albums, tags, cameras and lenses, favourites, photos or videos), and they are the same smart albums as in the Apple
app: both keep them in your Nextcloud. Tags, folders, the Archive and Recently Deleted are there too. Albums, places
and any selection can be **kept offline**, and smart offline keeps the photos you are likely to open next.

<table>
  <tr>
    <td><img src="docs/screenshots/linux-kde-albums.jpg" width="420" alt="Albums on KDE Plasma: Lisbon 2025, Rome 2021, Vienna 2019, Prague 2019, Barcelona 2014 and Berlin 2014 as cards with their cover"></td>
    <td><img src="docs/screenshots/linux-gnome-search.jpg" width="420" alt="Search: “Lisbon 2025” understood as a date chip “2025” and a place chip “Lisbon”, with the twelve photos from January 2025"></td>
  </tr>
  <tr>
    <td align="center">Albums (KDE Plasma)</td>
    <td align="center">Search in your own words</td>
  </tr>
</table>

## Find any photo

Type the way you think: "Lisbon 2025" becomes chips for a place and a year, and each chip can be removed or changed.
Search looks at places, dates, file names, albums, tags and people, and at captions where your server makes them. The
**command palette** (Ctrl+K) jumps to any album, place or page and runs any command. On Linux, your albums, people and
places also show up in **KRunner** and the **GNOME Shell** search.

<p align="center">
  <img src="docs/screenshots/linux-gnome-command-palette.jpg" width="640" alt="The command palette over the albums: “Lis” finds the place Lisbon, the album Lisbon 2025, Places and “Search Photos for Lis”">
</p>

## Edit without losing the original

Edits are saved as a small recipe next to your photo on your Nextcloud, never in the photo itself, so they can be
changed or undone at any time — and they are **the same recipes as in the Apple app**: edit on your Mac or iPhone,
continue on your PC, and the other way round. There are light, colour, crop and rotate, filters, curves, a colour mixer,
a sky mask, a **Remove** brush for dust and small distractions, a RAW panel for camera files, Live Photo effects (loop,
bounce, long exposure) and presets that are shared with the Apple app. Copy the edits of one photo and paste them onto
others. The live preview runs on the graphics card; **Apply to File** writes the result into the photo and keeps the
original as a version on your Nextcloud, and **Edit in…** opens the photo in another editor and uploads what you save.

Masks for the subject, the background and people need image segmentation from the operating system. The app has none
on Linux and does not use Windows' own AI yet, so these masks change nothing there; recipes made in the Apple app keep
them.

<table>
  <tr>
    <td><img src="docs/screenshots/linux-gnome-editor.jpg" width="420" alt="The editor with a fountain on Rossio square in Lisbon and the Adjust panel: exposure, contrast, saturation, warmth and vignette changed, and the history of these changes"></td>
    <td><img src="docs/screenshots/linux-gnome-editor-presets.jpg" width="420" alt="The editor's Presets panel with previews of Vivid, Warm, Cool, Matte, Black &amp; White, Dramatic Sky, Portrait Pop and Clean Night"></td>
  </tr>
  <tr>
    <td align="center">Adjust</td>
    <td align="center">Presets, shared with the Apple app</td>
  </tr>
</table>

## Tools for photographers

Rate with 1–5, pick with P and reject with X — in the grid, the viewer or the full-screen **culling view** with its
loupe, focus peaking, clipping warnings and histogram. Ratings and flags are the same as in the Apple app. **Compare**
puts two to four photos side by side, **Similar Photos** finds the other shots of a moment, and **Insights** shows which
cameras, lenses, focal lengths and apertures you use. **Clean Up** gathers duplicates, similar shots, large videos and
screenshots and says how much space each would free. Fix the dates and places of many photos at once, rename with
patterns, geotag from a GPX or KML track, and let folder rules sort new photos into date folders and albums.

<table>
  <tr>
    <td><img src="docs/screenshots/linux-gnome-culling.jpg" width="420" alt="The culling view: a photo of a basilica in Rome with its camera settings, “Sharp” and “Highlights clipped (5 %)”, a histogram, rating stars and a filmstrip of the album"></td>
    <td><img src="docs/screenshots/linux-gnome-insights.jpg" width="420" alt="Insights: bar charts of the cameras, focal lengths and apertures used in the library"></td>
  </tr>
  <tr>
    <td align="center">Culling</td>
    <td align="center">Insights</td>
  </tr>
</table>

## Backup, upload and import

- **Backup** watches the folders you choose (your camera roll, your Pictures folder…) and uploads new photos and
  videos in full quality. Before the first run it says what is already on your Nextcloud — uploaded by the phone apps,
  the web or another PC — and never uploads it twice. Photos that are not backed up yet stand in the Library with a
  badge, and **Back Up Now** sends any of them at once.
- **Memory cards, cameras and phones:** plug them in and import their new photos, or let the app do it every time.
- **Import Library** reads a Google Takeout or an iCloud Photos export, also straight from its ZIP files, and keeps
  dates, albums and favourites.
- **Upload** files and folders from the app, by drag and drop, from the file manager (Send to, Dolphin, Files) or from
  the command line, into the folder and album you choose. Large files are uploaded in chunks and resume.
- **Free up space** moves backed-up photos from the PC to the trash, only after checking that each one is on your
  Nextcloud. **Bandwidth limits** for uploads and downloads; backup waits on metered connections.
- **Nextcloud desktop client:** photos in folders the client syncs are used from there and never uploaded by the app;
  the client's accounts are offered when you sign in.

<p align="center">
  <img src="docs/screenshots/linux-gnome-backup.jpg" width="860" alt="The Backup page before the first run: “Already on your server: 3 · Will upload: 3”, a Start Backup button, and the three photos that are not backed up yet">
</p>

## Make something with your photos

**Collages and cards** (grid, mosaic, prints, magazine) as JPEG, PNG or a print-size PDF; **postcards** with a note,
sent as a link by e-mail; a **sticker book** in the Apple app's format; **weekly prompts** that give you something to
photograph; and a **family library** that suggests the photos in a family member's shared folder that belong with
yours.

<p align="center">
  <img src="docs/screenshots/linux-gnome-collage.jpg" width="860" alt="The collage editor with five photos from Lisbon in a grid, and the layout, format, theme, spacing and text settings beside it">
</p>

## Your photos around you

A **photo of the day**, the desktop **wallpaper** (and on Windows the lock screen) changing to your favourites or an
album, a full-screen **photo frame** that keeps the display awake, a **screensaver** on Windows, **Guest Mode** to hand
over the PC showing one album and nothing else, and **Add from Phone**: a QR code that lets any phone upload into an
album for an hour, without an app. Album covers and backgrounds take their colour from the photos.

## At home on your desktop

**On Windows** the app uses the Fluent look of Windows 11, with its commands in the title bar and no menu bar, like the
Photos app. It adds **Send to › Nextcloud Photos** and Explorer commands (in the Windows 11 context menu with the MSIX
package), receives files from the **share** sheet, can be the **default image viewer** (a fast local viewer that says
whether a photo is already on your Nextcloud), offers **Windows Hello** for the app lock, and drags photos into Explorer
as files that download when dropped. *All of this is built and tested automatically — much of it on a Windows desktop
in CI — but not yet by a person.*

**On GNOME** it has a header bar with the window's own buttons, libadwaita-style controls and Adwaita icons; **on KDE
Plasma** it uses Breeze, its icons and a menu bar (Ctrl+M hides it). It talks to the desktop through portals
(wallpaper, background, notifications, e-mail, keeping the screen on), adds **Dolphin** and **Files (Nautilus)** menu
entries, answers **KRunner** and **GNOME Shell** search, and shows a **tray** icon where the desktop has one.

**Everywhere** it keeps running in the tray and starts at login when backup is on, shows your server's notifications,
opens `nextcloudphotos://` links (the same as the Apple app's), keeps working offline, follows dark mode and Reduce
Motion, and can be configured by administrators with **policies** (registry on Windows,
`/etc/nextcloud-photos/policy.json` on Linux): server, account, backup, app lock, logging, map tiles.

<p align="center">
  <img src="docs/screenshots/linux-gnome-settings.jpg" width="560" alt="Preferences on GNOME, at Storage: space for previews, clear cache, available offline with Keep originals, and the Nextcloud desktop client">
</p>

## Private by design

- **Your photos stay on your Nextcloud.** No analytics, no ads, no crash uploads; the diagnostics log leaves your PC
  only when you export it.
- **No AI models of our own.** Faces and captions come from your server (Recognize). Similar photos, duplicates and the
  best shot use classic image processing on your PC. Anything more uses only what the operating system provides; the
  app never ships or downloads a model.
- **Maps you choose.** Map tiles come from OpenStreetMap by default, are cached for 30 days and never fetched in
  advance; the tile server is a setting (and a policy). Looking up the countries of your trips asks OpenStreetMap's
  Nominatim only after you agree.
- **Locked when you want it.** An app lock with a PIN (or Windows Hello); the Archive always asks first; passwords are
  kept in the system's keychain.

## For everyone

The photo grid, the map and every control have names for screen readers, everything works with the keyboard, and
animations follow the system's Reduce Motion setting. A built-in audit checks every screen; Orca on Linux has been
tried, Narrator and NVDA not yet ([docs/ACCESSIBILITY.md](docs/ACCESSIBILITY.md)). The app is in English today; every
text is ready for translation.

## Requirements

- **Server:** Nextcloud 33 or later with its [Photos](https://github.com/nextcloud/photos) app (included with
  Nextcloud). Newer Photos versions add features, which the app switches on by itself.
- **Optional server apps:** [Recognize](https://apps.nextcloud.com/apps/recognize) for People; Notifications, Tags and
  Trash bin for notifications, tags and Recently Deleted.
- **PC:** Windows 11 (x64), or a current Linux desktop (x86_64) — GNOME, KDE Plasma or another one, on Wayland or
  X11.

---

## For developers

The specification is [docs/SPEC.md](docs/SPEC.md) (since 2026-12-03 it follows the code), what is built and how it was
verified is [docs/STATUS.md](docs/STATUS.md); measurements are in [docs/PERFORMANCE.md](docs/PERFORMANCE.md), the
accessibility audit in [docs/ACCESSIBILITY.md](docs/ACCESSIBILITY.md). The Apple app's specification and the server's
wire formats are in [docs/reference](docs/reference).

### Building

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
UndefinedBehaviorSanitizer. See [docs/TESTING.md](docs/TESTING.md).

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
([docs/RELEASE-CHECKLIST.md](docs/RELEASE-CHECKLIST.md)).

### Running without a browser login

Debug builds sign in from an environment variable (for screenshots and tests); `NCP_PROFILE` gives an instance its own
data folder:

```sh
NCP_PROFILE=test PHOTOS_DEBUG_LOGIN='nc://login/server:http://localhost:8080&user:admin&password:<app password>' ./build/src/app/nextcloud-photos
```

A running debug build also takes automation commands from a second launch, e.g.
`nextcloud-photos --automation "navigate albums"` or `--automation "screenshot /tmp/shot.png"` (the commands are in
`src/ui/qml/Automation.qml` and `OverlaysAutomation.qml`; release builds answer only when started with `NCP_AUTOMATION=1`).
`NCP_LOOK=windows|kde|gnome` forces a look and `NCP_COLOR_SCHEME=dark` dark mode. The screenshots above were taken this way under Xvfb.

## Contributing

Pull requests against `main`, one feature or fix each, signed off ([DCO](https://developercertificate.org/)), with
tests for new logic and REUSE information for new files. Security issues: please report them as described at
[nextcloud.com/security](https://nextcloud.com/security/).

## Licence

GPL-2.0-or-later, see [LICENSE](LICENSE). The Nextcloud name, logo and app icon are trademarks of Nextcloud GmbH
(`LICENSES/LicenseRef-NextcloudTrademarks.txt`). The screenshots show sample photos from Wikimedia Commons under their
authors' licences and OpenStreetMap map tiles (`LICENSES/LicenseRef-Screenshots.txt`).
