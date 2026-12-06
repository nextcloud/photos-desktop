<!--
SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
SPDX-License-Identifier: GPL-2.0-or-later
-->

# Nextcloud Photos for Windows and Linux — Specification

Version 1 · 2026-11-30, updated 2026-12-03 · Status: v1 in progress (what is built: `STATUS.md`)

This document says **what** to build and the decisions behind it. It is written for the engineer (or Claude Code session)
who implements the app. The decisions in §2 were made by the product owner, Frank Karlitschek, in an interview on
2026-11-30. Don't ask about them again. Change them only when the owner asks. Where this spec leaves something open,
pick the conventional solution, write it down in the repo's `docs/SPEC.md` (§13.1) and go on.

> **2026-12-03, owner decision: the spec follows the code.** The code in `nextcloud/photos-desktop` at that date is the
> base of v1. Where this spec and the code disagreed, the spec was changed to describe the code, not the other way
> round: C++23, CMake ≥ 3.25, Qt 6.10 as the minimum, GitHub Actions CI next to the local `scripts/check.sh`, a
> repository with its history, SQLite from the system or vcpkg, edit recipes up to version 2, the self-updater, the
> extra packages (MSIX, portable zip, AppImage) and the automation interface in release builds behind
> `NCP_AUTOMATION=1`. Roadmap features that were already built are marked **implemented ahead of the v1 milestones**
> (§14) instead of being removed. v1 requirements that are not built yet stay in this spec and are marked **open**
> (§13). The spec of 2026-11-27 that the code was first written against is kept in `archive/` with a map of its
> section numbers to this one.

---

## 0. Documents in this folder

| File | What it is |
|---|---|
| `SPEC.md` | This specification: product, decisions, architecture, features, milestones. |
| `HANDOFF.md` | How to hand this spec to Claude Code. |
| `STATUS.md` | What is built, how it was verified, and what is open, per milestone (§12). |
| `archive/SPEC-2026-11-27.md` | The earlier spec the first code was written against. `archive/SPEC-section-map.md` maps its section numbers (still cited as "SPEC §n" in older code comments) to this spec's. |
| `reference/server/photos-server-api.md` | **Wire formats** of the Nextcloud Photos server app (WebDAV, OCS, SEARCH bodies, albums, sharing, places, faces, previews, versions per Nextcloud release). Section numbers are cited as `server-api §n`. |
| `reference/server/photos-extended-api.md` | Extended Photos features that exist on development servers and may land upstream. It also holds the **constants of the client algorithms** (stacks, memories, duplicates, search parsing) that every client ports exactly. Cited as `extended-api <anchor>`. |
| `reference/apple-app/SPEC.md` | The full spec of **Nextcloud Photos for Apple platforms** (github.com/nextcloud/photos-apple). Use it for inspiration and for details that this spec only names. It is not a requirement list for this app. Cited as `Apple §n`. |
| `reference/apple-app/EDIT-FORMAT.md` | The **edit recipe** format. This app must read and write it compatibly (§7.15). |
| `reference/apple-app/SERVER-COMPANION.md` | Optional server APIs (S1–S9) that native apps use when present. |
| `reference/apple-app/nextcloud-ios-and-nextcloudkit.md` | Notes on Login Flow v2 and the Files app's naming schemes (iOS-specific parts don't apply). |

The reference files were copied from `nextcloud/photos-apple` at commit `0e70f2b` (2026-11-28, MIT). When they
disagree with this spec, this spec wins for this app. When they disagree with the server's code, the server's code wins.
Fix the reference file and say so in the PR.

---

## 1. Product

### 1.1 Goal

A first-class desktop photo app for Windows and Linux, for photos and videos stored in Nextcloud. It should feel like the
photo apps people know: Windows Photos, Apple Photos on the Mac, Google Photos, and the Nextcloud Photos apps for iPhone,
iPad and Mac. It does what the Nextcloud Photos web app does: timeline, albums, sharing, places, map, people, tags,
memories. It adds what a desktop app does best:

- browsing very large libraries quickly from a local index,
- backing up the PC's photo folders,
- importing from cameras, memory cards and phones,
- offline albums,
- non-destructive editing that round-trips with the Apple app,
- running quietly in the tray.

The Nextcloud desktop sync client manages files. Nextcloud Photos manages photos: users never have to think in folders
unless they want to.

### 1.2 Target users

- People who replace Google Photos, iCloud Photos or OneDrive Photos with their own or their company's Nextcloud, and who
  sort, look through and share photos on a PC.
- Families who share albums.
- Photographers who come home with a memory card full of photos.
- Users of the Nextcloud desktop client and the Photos web app.

### 1.3 Non-goals (v1)

- General file management or file sync (that is the desktop client).
- macOS as a release platform. The app builds and runs on macOS **for development only** (§3.4). Mac users have the
  Apple app.
- Video editing (only metadata of videos can be changed).
- End-to-end encrypted folders (the Photos server app can't index them either).
- Running or shipping own machine-learning models (§2, AI).
- White-labelling. Keep the branding in one place (§4.9) so it can be added later.

---

## 2. Decisions (final)

**Owner** = decided by the owner on 2026-11-30, or on 2026-12-03 where the row says so ("the spec follows the code").
**Spec** = a default chosen while writing this spec; the owner may change it, and the implementer may refine it with a
written reason.

| Topic | Decision | By |
|---|---|---|
| Name, identity | **Nextcloud Photos**, official Nextcloud branding, published by Nextcloud GmbH. | Owner |
| Repository | **github.com/nextcloud/photos-desktop**, **with its history**: the code that is there on 2026-12-03 is the v1 base (no fresh repository, no history rewrite). The earlier, abandoned attempt was renamed to `photos-desktop-old`; don't look at, copy from or mention that code. | Owner (2026-12-03) |
| Platforms | **Windows and Linux** are the release platforms. macOS builds are for development only. | Owner |
| Technology | **Qt 6 with Qt Quick/QML for the UI, C++ for everything else.** This is the same base as the Nextcloud desktop client. | Owner |
| Minimum versions | **Windows 11** (x64). **Current Linux distributions**: Ubuntu 24.04 LTS and newer, Fedora 41+, Debian 13, openSUSE Tumbleweed, with KDE Plasma 6 and GNOME 46+, on Wayland and X11. **Qt 6.10 or newer** (what CI, the release builds and the Flatpak's KDE runtime 6.10 use). **C++23. CMake ≥ 3.25.** | Owner (2026-12-03) |
| Look | **Native on each platform.** Windows: Windows 11 / Fluent look (Qt's `FluentWinUI3` style, Mica backdrop, Segoe Fluent Icons). Linux follows the desktop: Breeze on KDE (`org.kde.desktop` style when installed), an Adwaita-like look on GNOME and other desktops. Nextcloud blue is the accent unless the platform's accent colour is chosen in Settings (§6.5). | Owner |
| Scope of this spec | **A solid core v1, with the rest as a roadmap.** §7 lists the v1 features. §14 lists the Apple app's further features as later milestones. Roadmap features that are already built stay in the app; §14 marks them "implemented ahead of the v1 milestones". | Owner (amended 2026-12-03) |
| Desktop sync client | **Independent, but aware.** The app has its own server connection and cache and works without the sync client. If the sync client is installed, the app offers its accounts at login and reads **locally synced copies** instead of downloading the same files again (§5.6). It never writes inside sync folders. | Owner |
| Backup | **Watched folders**, **camera and memory-card import**, and **phone import** (Android via MTP/PTP, iPhone via PTP). Duplicate protection is a core requirement (§7.17). | Owner |
| Offline | **Cache plus pinned albums.** The whole library index and recently seen thumbnails are cached. Users can pin albums, people, places or a selection to keep the originals on disk. | Owner |
| Server | **Nextcloud 33 and later.** Core features work with the Photos app that ships with each of these versions. Extended features are detected **at runtime** (§5.3). | Owner |
| Server changes | **As few as possible.** Prefer client-side solutions that use existing APIs. Use the optional companion APIs (`SERVER-COMPANION.md`) when a server has them, and fall back otherwise. If a feature can't work without a server change, flag it before work on it starts. | Owner (standing rule) |
| Licence | **GPL-2.0-or-later**, the same as the Nextcloud desktop client. Code from `nextcloud/desktop` may be reused with attribution, for example account handling, Login Flow v2 and credential storage. REUSE-compliant SPDX headers everywhere. | Owner |
| Editing | **Editing compatible with the Apple app.** Non-destructive edit recipes in the format of `EDIT-FORMAT.md`, so an edit made on the Mac shows on the PC and the other way round. The app reads and writes recipe **versions 1 and 2** (version 2 is implemented ahead of the milestones, §14 R1); it writes version 2 only when a recipe uses a version-2 tool. | Owner (2026-12-03) |
| AI | **Server first, plus what the operating system provides.** Faces, tags and captions come from the server (Recognize, Assistant/TaskProcessing). On the device the app uses only OS-provided AI, for example Windows OCR (`Windows.Media.Ocr`). The app never ships, downloads or runs ML models of its own. Classic image processing that is not ML is fine. | Owner |
| Accounts | **Several accounts, one active per window.** Backup is bound to one account. | Owner |
| Privacy | **Optional app lock** (Windows Hello on Windows, an app PIN on Linux). The **Archive (hidden photos) always asks for authentication.** | Owner |
| Desktop integration (v1) | **Tray icon and background backup**: the app runs in the tray, can start with the session and backs up while its window is closed. Other integrations are on the roadmap (§14 R3): default image viewer, "Send to" in the file manager, system notifications, desktop search. All four are implemented ahead of the v1 milestones. | Owner |
| Packaging (v1) | **Windows: signed MSI and winget. Linux: Flatpak on Flathub.** The release workflow also builds an **MSIX**, a **portable zip** and an **AppImage** (implemented ahead, §14 R4); publishing to the Microsoft Store and distribution packages stay on the roadmap. | Owner (amended 2026-12-03) |
| Updates | **The app updates itself** where no store does it: it checks a signed feed (Ed25519; GitHub releases until Nextcloud's feed exists, §15). The MSI build downloads the installer, verifies its SHA-256 and installs it after asking, never while uploads, a backup or a device import run; the AppImage shows where to get the new image (and carries zsync data for AppImageUpdate). winget, Flathub and the Store update their packages themselves. | Owner (2026-12-03) |
| Map | **OpenStreetMap through Qt Location.** The tile server is configurable (for example a company's own), and the app follows OSM's tile usage policy. | Owner |
| Languages | **All languages of Nextcloud's Transifex from the start**, right-to-left included. | Owner |
| Development and testing | Build and run on the **owner's Mac** for fast iteration. Test on **local Windows 11 and Linux VMs**. Build and run headless on the **devel server** (Linux, Xvfb). **GitHub Actions CI is kept**: `build.yml` builds Linux, Windows and macOS with warnings as errors, runs the unit tests (on Windows also on a real desktop session and against the installed MSI) and REUSE; `release.yml` builds the packages. The same checks run locally with `scripts/check.sh` / `scripts/check.ps1` (§11), for machines and times without Actions. | Owner (2026-12-03) |
| Automation | The automation interface (§11.3) is **in every build**: debug builds answer it, release builds only when the environment has `NCP_AUTOMATION=1` (CI drives the installed app that way). It is local to the user's session (the single-instance socket) and never listens on the network. | Owner (2026-12-03) |
| App id | `com.nextcloud.photos` (Flatpak id, D-Bus name, Windows AppUserModelID `Nextcloud.Photos`). | Spec |
| Data paths | Use the app's own folder name `nextcloud-photos` (the application name, with an empty organisation name; `nextcloud-photos-qt` for the macOS development build), never `Nextcloud`. The Nextcloud desktop client owns `…/Nextcloud/`, and Qt's default organisation/application paths would nest inside it. | Spec (as built) |
| Persistence | SQLite (≥ 3.45, WAL, FTS5 with the trigram tokenizer) through a small own C++ wrapper. **Not vendored:** CMake finds the system's SQLite (`find_package(SQLite3 REQUIRED)`): the distribution's or Homebrew's for development, vcpkg's `sqlite3[fts5]` on Windows, the KDE runtime's in the Flatpak. Older than 3.45, the search index falls back to trigrams without `remove_diacritics`. Qt SQL is not used, because the app needs control over pragmas and FTS5. | Owner (2026-12-03) |
| Photo grid | A custom C++ `QQuickItem` that renders through the scene graph (§6.4). | Spec (verify with a spike in D0) |

---

## 3. Platforms and technology

### 3.1 Toolchain

- **Language:** C++23. Use no compiler extensions. Every warning is an error in the project's own code (`/W4 /WX` on
  MSVC, `-Wall -Wextra -Werror` on GCC/Clang). Third-party code is exempt.
- **Compilers:** MSVC 2022 (17.10+) on Windows; GCC 12+ (the AppImage is built with GCC 12 on the oldest supported
  glibc) or Clang 17+ on Linux; Apple Clang on macOS for development. `NCP_WARNINGS_AS_ERRORS` is on by default.
- **Build:** CMake ≥ 3.25 with Ninja. One top-level `CMakePresets.json`: `dev-debug`, `release`, `ci`, `asan`
  (sanitizers), `release-all-deps` (every optional library of §3.2 required, `NCP_REQUIRE_ALL_DEPS`) and
  `windows-release-all-deps` (vcpkg toolchain).
- **Qt:** 6.10 is the minimum and must keep building (CI uses 6.10.1, the Flatpak the KDE runtime 6.10). Developers may
  use newer Qt, but don't use any API newer than 6.10 without a version check. Modules: Core, Gui, Widgets, Quick,
  QuickControls2, Qml, Network, Concurrent, Svg, Multimedia, Location, Positioning, ShaderTools, LinguistTools, Test,
  QuickTest; DBus on Linux. Optional, each switching a part on: Quick3D (the travel globe), WebSockets (notify_push),
  PrintSupport (printing).
- **Dependencies on Windows:** vcpkg in manifest mode: the checked-in `vcpkg.json` names the libraries and pins their
  versions with its baseline.
- **Dependencies on Linux:** distribution packages for development; Flatpak modules for releases.
- **Dependencies on macOS:** Homebrew for development.

### 3.2 Dependencies (complete list for v1; anything else needs a written reason and a GPL-2.0-compatible licence)

| Library | Use | Licence |
|---|---|---|
| Qt 6.10+ | everything | LGPL-3.0 (Qt Quick 3D, optional, for the globe: GPL-3.0) |
| SQLite 3.45+ with FTS5 (system, Homebrew, vcpkg or the Flatpak runtime) | store | public domain |
| QtKeychain | credentials (Windows Credential Manager, Secret Service/KWallet on Linux, Keychain on macOS) | BSD-3-Clause |
| libheif (+ libde265 for decoding, x265 for encoding) | HEIC/HEIF/AVIF decoding and HEIC encoding for edited copies (encoding is **open**: copies are JPEG or PNG today; the Flatpak already builds libheif with x265) | LGPL-3.0 (x265: GPL-2.0-or-later) |
| LibRaw | RAW thumbnails and decoding | LGPL-2.1 / CDDL-1.0 |
| Exiv2 | reading and writing EXIF/XMP/IPTC (capture time, GPS, orientation, camera details) | GPL-2.0-or-later |
| libgphoto2 (Linux only) | camera and phone import over PTP/MTP (§7.18) | LGPL-2.1 |
| minizip (zlib's, or minizip-ng's compatibility API) | reading Google Takeout and iCloud exports in place (§14 R9, implemented ahead) | Zlib |
| C++/WinRT and the Windows SDK (Windows only) | Windows Hello, OCR, metered network, power state, Mica, portable devices (WPD) | MIT / Windows SDK |

Video uses **Qt Multimedia** with its FFmpeg backend. HEVC and other patented codecs: on Windows, prefer the
operating system's decoders (Media Foundation, which includes the HEVC extension when the user has it) where Qt
Multimedia can use them. On Linux, rely on what the Flatpak runtime's FFmpeg extension provides. Check the licensing of
bundled codecs with the owner before the first release (§15).

### 3.3 Formats

- **Images:** JPEG, PNG, HEIC/HEIF, AVIF, WebP, GIF (first frame in the grid, animated in the viewer), TIFF, and RAW
  (DNG and the common camera formats, through LibRaw).
- **Video:** MP4/MOV (H.264, HEVC), WebM, MKV, AVI where the decoder allows. If a video can't be played, the server's
  rendition is used where available (Apple §5.5.3). Otherwise the app offers "Download" and "Open with…".
- **Live Photos:** the still and its hidden `.mov` motion part, as on the server (Apple §5.5.4).

### 3.4 The macOS development build

The app builds and runs on macOS with the same code. The only platform layers there are stubs or simple versions: the
Keychain through QtKeychain, no WPD/gphoto2 import, no tray autostart. It is never released. Its purpose is fast
iteration on the owner's Mac: UI work, sync, store, editor. Every feature must still be checked on Windows and Linux
before its milestone is done (§11).

---

## 4. Architecture

### 4.1 Repository layout

As built (2026-12-03):

```
photos-desktop/
  CMakeLists.txt  CMakePresets.json
  src/
    model/        value types, ids, feature flags; no I/O, no Qt GUI (QtCore only)
    domain/       pure algorithms: day grouping, stacks, memories, duplicates, search parsing, backup matching,
                  films, culling, organising rules …; depends only on model
    net/          HTTP client, DAV/OCS clients, XML builders and parsers, Login Flow v2, feature detection,
                  chunked upload
    store/        SQLite wrapper, schema and migrations, queries, sync engine, outbox
    media/        image decoding, preview cache, image pipeline, video and Live Photo loading
    edit/         edit recipes (versions 1 and 2), recipe sync, CPU renderer, GPU renderer (QRhi shaders), presets
    backup/       watched folders and their watchers (ReadDirectoryChangesW / inotify / UDisks2), device import
                  (WPD / gphoto2 / mounted cards), library imports, ledger, matcher, upload queue
    platform/     the platform layer: tray, autostart, Hello/PIN, notifications, wallpaper; linux/, macos/
    core/         composition root: accounts, credentials, per-account services, app-wide state, policies, updater
    ui/           C++ view models exposed to QML, PhotoGrid item, image providers; qml/ with the screens,
                  components and the looks (Fluent, Breeze, Adwaita-like), Theme.qml, Automation.qml
    app/          main(), command-line handling, single instance, Windows resources
    screensaver/  the Windows screen saver (NextcloudPhotos.scr)
  shell/          file-manager integration: Explorer command (Windows), Dolphin, Nautilus, KRunner, GNOME Shell search
  tests/          one Qt Test suite per area (test_*.cpp), fixtures recorded from servers, golden renders
  packaging/      windows/ (WiX MSI, MSIX manifest, winget manifests), linux/ (Flatpak manifests, metainfo), tools/
  scripts/        check.sh / check.ps1 (§11.1), renumber-spec-refs.py
  tools/          golden-render export (macOS), fitted edit tables, translation and performance helpers
  i18n/           Qt Linguist files (photos_<lang>.ts; .tx/config for Transifex)
  docs/           SPEC.md (this file), STATUS.md, PERFORMANCE.md, ACCESSIBILITY.md, UPSTREAM.md, reference/, archive/
  .github/        workflows/build.yml, workflows/release.yml
  LICENSES/  REUSE.toml  .clang-format  .clang-tidy  .tx/
```

`docs/ARCHITECTURE.md` (D0) is **open**.

Modules depend downwards only: `model ← domain ← net ← store ← media ← edit/backup ← core ← platform ← ui ← app`
(the libraries in `src/CMakeLists.txt` link in this order). `platform` sits on `core` and is used by `ui` and `app`;
`core` and `backup` do not use it. `domain` is pure and can be unit-tested without a server or a GUI.

### 4.2 Layers

1. **Networking (`net`)**
   - One `ServerConnection` per account. It holds a `QNetworkAccessManager` (in a worker thread), the user agent, the
     credentials, and the certificate trust and client-certificate settings.
   - Typed requests for everything under `/remote.php/dav`: SEARCH, PROPFIND, PROPPATCH, REPORT, MKCOL, COPY, MOVE,
     DELETE, PUT. Covered paths: `files/`, `photos/`, `photospublic/`, `recognize/`, `systemtags*`,
     `comments/photos_album`, `trashbin`, `versions`.
   - An own multistatus parser (`QXmlStreamReader`) that keeps **all** properties.
   - **Building XML request bodies:** small, tested builder functions that escape every value.
   - **OCS client:** always send `OCS-APIRequest: true`. The classic Photos routes need it to pass the CSRF check.
   - **Chunked upload v2** (§7.16).
   - **Retries:** exponential back-off for 5xx, 429 and timeouts. Honour `Retry-After`.
2. **Store (`store`)**
   - One SQLite database per account and one small global database (accounts, app settings).
   - All UI reads come from the store. The network only writes into the store, so the store is the single source of
     truth and offline browsing comes for free.
   - Schema: §5.4.2.
3. **Sync engine:** one per account, on its own thread (§5.4).
4. **Outbox:** every user write is applied optimistically to the store and queued in the `operation` table. Examples:
   favourite, add to or remove from album, delete, archive, metadata edit, tag change, edit recipe. A worker sends the
   queue with retries. This works offline. The conflict rules are those of Apple §5.4.5; port them as written.
5. **Media pipeline (`media`):** previews, originals, video, Live Photos, the editing renderer (§5.5, §7.15).
6. **Feature model:** a `ServerFeatures` value per account (§5.3). Views and services consult it. UI for a feature the
   server doesn't have is hidden, not disabled. Where the user would wonder where it went, a short explanation is
   shown instead (for example "People needs the Recognize app on your server").

### 4.3 Threads

- The GUI thread runs QML and view models only. No disk or network I/O, no SQLite queries over a few milliseconds and
  no image decoding happen there.
- Workers:
  - network: one thread per account;
  - store: one writer connection per account database, plus a pool of reader connections (WAL);
  - image decoding: a `QThreadPool` sized to the number of cores minus one;
  - backup: one thread, plus hashing in the pool.
- View models get data as immutable snapshots or through `QAbstractListModel`s fed with change sets from the store's
  change notifications.

### 4.4 Single instance, tray and background

- Only one instance per user session. A second launch hands its arguments (for example a `nc://login` link, or a
  public album link) to the running instance through a `QLocalServer` named after the app id and the user, then exits.
- **Closing the main window** hides it to the tray when backup is on or a transfer is running. A notice says so the
  first time. Otherwise the app quits.
- **Quit** in the tray menu or the app menu ends the app. If transfers are running, the app asks first.
- **Tray menu:**
  - open Nextcloud Photos;
  - backup status line ("Up to date", "Uploading 12 of 340", "Paused: metered network");
  - pause or resume backup for 1 h, until tomorrow, or until resumed;
  - import from a connected device (when one is present);
  - Settings;
  - Quit.
- The tray icon shows the state: idle, uploading, paused, error. Hovering over the icon shows the state as text.
- **Start with the session:** set up during backup setup, and changeable in Settings. On Windows, a per-user
  `Run` registry entry. On Linux, an XDG autostart entry. Inside Flatpak, request it through the Background portal
  (`org.freedesktop.portal.Background.RequestBackground` with `autostart`; **in progress**). Started this way, the app
  starts minimised to the tray (`--minimized`).
- GNOME without the AppIndicator extension has no tray. There the app detects the missing StatusNotifierWatcher, shows
  the backup state in its window only, and keeps running in the background through the Background portal while backup
  is on. Settings explains the situation. (**Open:** the detection and the explanation are not built yet.)

### 4.5 Logging and diagnostics

- Use Qt logging categories, one per module.
- Keep a rotating log file in the app's data folder: at most 1 MB per file and three files. Redact entries when they
  are written: no account names, hosts, paths, file names, tokens or passwords.
- Settings → Advanced → "Export diagnostics…" writes a ZIP: the logs, the app and Qt version, the OS, the server
  version and the detected server features.
- No crash reporters or analytics that phone home.

### 4.6 Errors

Use typed errors per layer: `NetworkError`, `ServerError{status, ocsCode, message}`, `StoreError`. The UI shows plain
sentences, for example "The server is in maintenance mode" or "You can only add your own photos to a shared album".
A "Details" disclosure holds the technical text for support. A failed write is never silently swallowed: failed outbox
operations appear in a "Couldn't sync" banner with Retry and Discard.

### 4.7 Settings storage

- App settings: the global database.
- The server-side Photos user configuration is mirrored in the account database and written back through the Photos
  config API (Apple §7.25).
- Settings that follow the user across devices use the shared app-data files (§5.7).

### 4.8 Links and command line

- `nextcloudphotos://` deep links with the routes of Apple §4.8:
  `timeline`, `favorites`, `albums/<name>`, `places/<name>`, `faces/<name>`, `tags/<name>`, `folders/<path>`,
  `photo/<fileId>`, `search/<text>`.
  - Register the scheme on Windows (registry, written by the installer) and on Linux (`.desktop`
    `MimeType=x-scheme-handler/nextcloudphotos`).
- **Also handled:** `nc://login/…` links, public album links
  (`https://<host>/index.php/apps/photos/public/<token>`) and web links of a logged-in server
  (`…/index.php/apps/photos/…`).
- **Command line** (as built; every option goes to the running instance, §4.4):
  - `--minimized` (start in the tray);
  - links and local files as positional arguments (a file opens in the local viewer);
  - `--upload <files…> [--album <name>] [--folder <path>]` (what the file-manager integration calls);
  - `--self-test` (start, load the main window and Settings, quit; used on every package);
  - `--automation <command>` (§11.3);
  - the environment variable `NCP_PROFILE=<name>` gives a separate data folder and instance name (development and
    tests).

### 4.9 Branding

One `Brand` type holds:

- the name;
- the accent colour (`#0082C9`; on light backgrounds use `#00679E` for text and controls, for contrast);
- the logo assets;
- the default upload folder;
- the help, privacy and source URLs.

Nothing else hard-codes branding.

**Open:** there is no `Brand` type yet; the name, colours, URLs and the default upload folder are still written where
they are used.

---

## 5. Server integration

Wire formats are in `reference/server/photos-server-api.md`. The Apple spec (Apple §5) is a tested, detailed design for
the same server. **Port its rules** unless this section says otherwise; they cover many edge cases learnt the hard way.

### 5.1 Authentication and accounts

1. **Login Flow v2** (Apple §5.1.1, server-api §1):
   1. Normalise the URL: add `https://`, and never fall back to http silently. Offer "Use http" only after an https
      failure, with a warning.
   2. `GET status.php`: handle maintenance mode, untrusted certificates (step 4) and "not a Nextcloud".
   3. Check the major version. Below 33: "This server is too old (Nextcloud 33 or later is required)".
   4. `POST /index.php/login/v2`. Open the login URL in the **user's default browser** (`QDesktopServices::openUrl`).
      Show a waiting page with "Open the browser again" and "Copy link", and poll the endpoint every second until it
      returns `server`, `loginName` and `appPassword`. Stop after 20 minutes or on Cancel.
   5. `GET /ocs/v2.php/cloud/user` for the real user id and display name.
   6. Store the app password with QtKeychain under the service `com.nextcloud.photos`, never in the database.
2. **Login links:** paste or open `nc://login/server:…&user:…&password:…` and `nc://onetime-login/…`. Show the server
   and the user before logging in.
3. **Accounts of the desktop client** (§5.6): "Use an account from the Nextcloud desktop client" fills in the server
   and the user, then runs a fresh Login Flow. Each app has its own app password, so revoking one doesn't break the
   other. The app never reads the client's credentials.
4. **Certificates:** the system's trust by default. For an untrusted certificate, show its details (subject, issuer,
   validity, SHA-256 fingerprint) and let the user trust this host's certificate explicitly. Store the DER per host in
   the global database. A changed certificate is never accepted in two clicks: compare the old and new fingerprints
   (Apple §8). Client certificates (PKCS#12 import, the password in the keychain) are supported for mTLS.
5. **Several accounts:** the account id is `"<userId> <serverURL>"`. An account switcher sits at the bottom of the
   sidebar. One active account per window, and "New window" can show another account. Backup belongs to one account.
6. **401:** re-check with `cloud/user`. On a real 401, call `POST /index.php/core/wipe/check`. If a wipe is requested,
   delete all local data of the account, then confirm with `…/wipe/success`. Otherwise mark the account "Signed out"
   and ask the user to log in again. Keep the cache until the account is removed.
7. **Remove account:** revoke the app password (`DELETE /ocs/v2.php/core/apppassword`), delete the keychain items, the
   account database, the caches and the offline files, and stop the account's backup.
8. **User agent:** `Mozilla/5.0 (Windows|Linux) Nextcloud-Photos/<version>`.
   - Check the server's client regexes (`lib/public/IRequest.php`) before finalising: the app must not be taken for
     the desktop sync client (`mirall`).
   - "Devices & sessions" should show a sensible name. The app password's name is "Nextcloud Photos (<computer name>)".
9. **Managed setups:** Windows policy registry keys under `HKLM\Software\Policies\Nextcloud\Photos`, and a system
   config file `/etc/nextcloud-photos/policy.json` on Linux. The keys:
   - `serverUrl`: fixes the server;
   - `disableMultiAccount`;
   - `enforceAppLock`;
   - `disableBackup`;
   - `disableLog`.
   Their meaning is that of Apple §5.1.9.

### 5.2 Server versions

Use the table in server-api §17 and Apple §5.2. Never assume a feature from the version number when a probe is
possible. Use the version only as a coarse gate where no probe exists, for example editing date and GPS
(Nextcloud ≥ 35).

### 5.3 Feature detection

Port Apple §5.3:

1. Capabilities first, and the `photos` capability (companion S1) if present.
2. Then the Photos bootstrap: the companion config, else the initial-state scrape of `/index.php/apps/photos/` (keys in
   server-api §2.1, isolated in `InitialStateScraper` with fixtures per server version), else the defaults.
3. Then probes for what is still unknown.

Results are cached per account. They are refreshed at login, at app start when older than one hour, and from
Settings → Server → "Check again". Settings → Advanced lists the detected features, for support.

### 5.4 Local index and sync

The app keeps a **complete local index** of the user's media metadata (not the files). This makes the timeline
instant, works offline, and lets the map, memories, duplicates and search cover the whole library.

#### 5.4.1 What is indexed

As in Apple §5.4.1:

- **Timeline media:** files with an allowed MIME type under the user's `photosSourceFolders`, plus `/.archive`, with
  the properties listed there.
- **Collections:** albums, shared albums, places, people, tags, smart albums, and their membership.
- **Exclusions:** folders with `.nomedia` or `.noimage` files.
- **Fetched lazily per photo and cached:** EXIF details and face detections.

#### 5.4.2 Schema (per account)

Take the tables of Apple §5.4.2, adapted:

- `media`, `album`, `albumItem`, `place`, `placeItem`, `person`, `personItem`, `tag`, `tagItem`, `smartAlbum`,
  `operation` (the outbox), `offlinePin`, `offlineFile`, `previewCache`, `faceDetections`, `exifCache`, `syncState`,
  `searchIndex` (FTS5, trigram tokenizer with `remove_diacritics 1`).
- `editRecipe` (`fileId`, `etag` of the recipe file, `json`, `updatedAt`, `state`) for §7.15.
- `appDataFile` (`name`, `etag`, `json`) for §5.7.
- The backup tables (§7.17.3).
- `localCopy` (`fileId`, `localPath`, `size`, `mtime`, `checkedAt`) for synced copies (§5.6).

Migrations are numbered, run forward only, and are tested from every earlier schema version. Indexes as in the Apple
spec.

#### 5.4.3 Initial and incremental sync

Port Apple §5.4.3–§5.4.4:

- skeleton timeline from `timeline/days` when available;
- SEARCH in pages of 1000, newest first, with keyset paging;
- collections loaded in parallel at low priority;
- incremental sync from the root ETag plus the delta SEARCH;
- the favourites check;
- re-fetching asynchronously filled metadata at checkpoints;
- reconciliation for deletes and moves, including the "suspects" protection for storage that is not mounted;
- the companion change feed (S2) when present.

**Sync triggers on the desktop:**

- at launch;
- every 5 minutes while a window is visible, and every 30 minutes in the tray when backup is on;
- after own uploads;
- on "Sync now" (Ctrl+Shift+R);
- when the network comes back.

#### 5.4.4 Conflicts

Port Apple §5.4.5 exactly:

- The server wins, except for rows with queued operations.
- At most 5 parallel operations, and never two for the same file.
- Deletes and moves carry `If-Match`, with a fallback to lookup by file id.
- 423 is retried, then the operation is given up.
- An operation the server keeps answering with an error of its own (HTTP 5xx other than 503 maintenance) is given up
  after 20 such answers, or after 24 hours of them (at least 3): it moves to the failed list and its optimistic change
  is undone, as for a refusal. Being offline, timeouts and maintenance mode never give an operation up.
- 409 on "add to album" counts as success.

### 5.5 Previews, originals, video

- **Previews** (Apple §5.5.1):
  - Use `GET /index.php/apps/photos/api/v1/preview/{fileId}?x=N&y=N` for authenticated previews, `publicPreview` for
    public albums, and the trash-bin preview for deleted items.
  - Request only the buckets **64, 256, 1024 and 4096**. Pick the bucket from the tile size in **device pixels**
    (logical size × the screen's device pixel ratio, ratio capped at 2, tolerance 0.8). Windows and Linux use
    fractional scaling (125 %, 150 %); handle it.
  - Show the blurhash while loading.
  - Disk cache keyed by (account, fileId, etag, bucket), LRU. The default limit is 2 GB, adjustable from 500 MB to
    50 GB.
  - A memory cache of decoded images, sized to about 10 % of RAM, between 256 MB and 1 GB.
  - Prefetch around the scroll position and for the first screens of the timeline.
  - When there is no server preview (`nc:has-preview` false, or 404): use the local synced copy (§5.6) if there is one,
    else download the original (images under 50 MB). Make a thumbnail locally (libheif, LibRaw, QImageReader) and cache
    it like a server preview.
- **Full size:** progressive loading: blurhash → tile preview → 1024 → 4096 when zoomed in or on large screens → the
  original (when zoomed beyond 4096, on "Show original", or for HDR). Originals come from the local synced copy when
  there is one, else from DAV with progress. They are cached in the same LRU, with a separate cap of 2 GB unless
  pinned offline.
- **HDR:** v1 shows SDR. HDR display (gain-map JPEG/HEIC/AVIF on HDR screens) is on the roadmap.
- **Video:**
  - Play with Qt Multimedia (`QMediaPlayer` + `VideoOutput`).
  - Prefer a local copy (synced, offline or cached).
  - Otherwise stream through the app's own HTTP client: a seekable `QIODevice` that fetches byte ranges with the
    account's credentials and trust settings (`QMediaPlayer::setSourceDevice`).
  - If that doesn't work well with a backend, use the direct-download URL (`POST /ocs/v2.php/apps/dav/api/v1/direct`),
    but only for servers whose certificate the system trusts.
  - For formats that can't be played, see §3.3.
  - Grid tiles show the duration: companion S8 when present, else read when first played and cached.
- **Live Photos:** the motion part is never shown as an item of its own. The grid shows a "Live" badge. In the viewer,
  the motion plays on hover over the "Live" badge, on a click on it, or with the L key. Plain stills stay still. A
  setting, off by default, plays Live Photos in the grid on hover.

### 5.6 The Nextcloud desktop client (awareness, read-only)

The app must work fully without the desktop client. When the client is installed, the app uses what it can see,
**read-only**, and fails safe: any problem only means "no client data".

- **Finding the client's configuration:**
  - Windows: `%APPDATA%\Nextcloud\nextcloud.cfg`.
  - Linux: `$XDG_CONFIG_HOME/Nextcloud/nextcloud.cfg` (default `~/.config/Nextcloud/`). Also check the Flatpak
    client's `~/.var/app/com.nextcloud.desktopclient.nextcloud/config/Nextcloud/nextcloud.cfg`.
  - The Photos Flatpak needs read-only filesystem access to these paths.
  - Copy the file to a temporary file and parse the copy as INI. Never open the original with a writer.
- **Accounts:** the `[Accounts]` group, entries `<n>\url`, `<n>\dav_user`, `<n>\displayName`. Verified against
  `src/gui/accountmanager.cpp` of nextcloud/desktop at master `bca58fd2f` (2026-11-30).
- **Sync folders:**
  - Groups `<n>\Folders\<id>\…`, `<n>\Multifolders\<id>\…` and `<n>\FoldersWithPlaceholders\<id>\…`, with `localPath`,
    `targetPath`, `journalPath`, `paused` and `virtualFilesMode` (`off`, `suffix`, `wincfapi`, `xattr`, `openvfs`).
    Verified in `src/gui/folder.cpp` and `folderman.cpp`.
  - A folder belongs to a Photos account when `url` and `dav_user` match the Photos account's server and user id.
- **Never open the sync journal** (`.sync_*.db`): the client opens it with `PRAGMA locking_mode=EXCLUSIVE`, so reading
  it fails while the client runs and could disturb the client.
- **Local copies:** for an indexed file at server path `P` below a sync folder's `targetPath`, the candidate is
  `localPath + (P − targetPath)`. It is used only if **all** of these hold, and the result is cached in `localCopy`:
  - the file exists and is a regular file;
  - it is **not a virtual-file placeholder**:
    - `wincfapi`: no `FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS`, no `FILE_ATTRIBUTE_RECALL_ON_OPEN` and no
      `FILE_ATTRIBUTE_OFFLINE`. Use `GetFileAttributesW`. Never open a placeholder for reading, because that downloads
      it;
    - `suffix`: there is no `<name>.nextcloud` and the real file exists;
    - `xattr` and `openvfs`: treat files as placeholders unless verified otherwise (check the client's code before
      enabling them);
  - its size equals the server's `oc:size`;
  - its modification time equals the server's `d:getlastmodified` within ±2 s.
- **Uses of local copies:** originals for the viewer, the editor, export and video. Thumbnails when the server has no
  preview. Offline pins are satisfied without a second download (the pin is marked "kept by the desktop client" and
  falls back to its own download if the file disappears).
- **Never write, rename, move or delete** anything inside a sync folder. All changes go through the server; the client
  syncs them back.
- **Backup and sync folders** (§7.17.6): a watched folder inside a sync folder of the backup account is refused, because
  the client uploads it already. A watched folder that only overlaps another account's sync folder gets a warning.

### 5.7 Shared app-data files (`/.nextcloud-photos/`)

The Apple app keeps small JSON files in the user's own Nextcloud, in the hidden folder `/.nextcloud-photos/` (Apple
§16.4, §22.5). This app reads and writes the same files, so a user's devices agree.

**Rules for every file:**

- Read-modify-write the JSON object and **keep unknown keys and records**.
- Never write over a file whose `version` is newer than the app knows.
- Every write names the version it replaces (`If-Match`, or `If-None-Match: *` for a new file). On 412, read, merge and
  retry.
- Pull: one `PROPFIND` (depth 1) of the folder after each sync. Read a file only when its ETag changed.

**v1 uses these files:**

| File | Use in v1 | Format |
|---|---|---|
| `edits/<fileId>.json` | read and write, recipe versions 1 and 2 (§7.15) | `EDIT-FORMAT.md` |
| `album-covers.json` | read; write when the user picks a cover on a server without `nc:cover` (**open**) | Apple §16.8 |
| `smart-albums.json` | read and write (§7.7). Conditions this app doesn't know are kept and match nothing here. A smart album with such conditions shows "Edit on the device that created it". | Apple §16.4.1 |
| `settings.json` | read and write the keys this app has: square tiles, stack similar photos, album sort orders (**open**) | Apple §22.5 |

Implemented ahead of the v1 milestones: `edit-presets.json` (editor presets shared with the Apple app, §14 R1) and the
folder-rules lease `folder-rules.lock` (§14 R8). Other files (`people.json`, `folder-rules.json`, `family.json` …) are
left alone.

---

## 6. User experience

### 6.1 Principles

- **At home on the platform:**
  - it looks and behaves like a Windows 11 app on Windows, a KDE app on Plasma, a GNOME app on GNOME;
  - standard shortcuts, context menus everywhere, drag and drop, full keyboard use;
  - it is not a web page in a window and doesn't copy the Photos web UI.
- **Fast:** everything comes from the local store. Network work never blocks the UI.
- **Honest:** show sync and backup state clearly. Never claim that something is backed up or shared before the server
  has confirmed it.
- **Respect the server's model:** albums, folders and paths behave as in the web app, so users can switch between the
  web, the phone and the PC without surprises.

### 6.2 Window layout

- **One main window:** a **sidebar** on the left, the content on the right, and a slim toolbar above the content with:
  - the title;
  - the search field (Ctrl+F);
  - view options;
  - Select;
  - Upload / Import;
  - the sync state.
- **Sidebar sections:**
  - **Library** (the timeline), **Favorites**, **Memories**, **People**, **Places**;
  - **Albums**: "All albums" and **Shared** (shared albums and Shared with you) first, then pinned albums and the five
    most recently changed, **Smart albums**;
  - **More** (the utilities), collapsed: Folders, Tags, Archive, Recently deleted, Clean up, Backup first, then the pages
    to create and explore (Insights, Travel, Then and now, Weekly prompt, Stickers, Family library);
  - **the account**, at the bottom: avatar, name, the backup state; a click opens the account menu.
- **The viewer** opens in the same window over the content, with Escape to go back. "Open in new window" is available
  for a photo, an album, a person or a place.
- **Settings** open in their own dialog/page, platform style:
  - a Settings page with a navigation list on Windows;
  - `KCM`-like pages on KDE;
  - a preferences dialog on GNOME.
- **Narrow windows** (below 900 px wide) collapse the sidebar: a button in the page header opens it over the page; on
  Windows a rail of icons stays (NavigationView's compact pane). The minimum window size is 720 × 480.
- **Window and app state are restored** at the next start: size, position, maximised state, sidebar width, the last
  screen.

### 6.3 Platform looks

`qml/looks/` holds three looks over the same screens. A look is chosen at start from the desktop and can be overridden
in Settings → Appearance (for testing, also with `NCP_LOOK=windows|kde|gnome`).

| | Windows | KDE Plasma | GNOME and others |
|---|---|---|---|
| Controls | Qt Quick Controls `FluentWinUI3` | `org.kde.desktop` (qqc2-desktop-style) when installed; else Fusion with the Breeze palette | own Adwaita-like control styling over Basic (libadwaita colours, radii, spacing) |
| Window | Mica backdrop (`DwmSetWindowAttribute` `DWMWA_SYSTEMBACKDROP_TYPE`; **open**), native title bar, Windows 11 corner rounding | native decorations | client-side header bar (title and actions in one bar) where the compositor allows; else native decorations |
| Icons | Segoe Fluent Icons (system font) | the Breeze icon theme by name, bundled fallback | Adwaita symbolic icons by name, bundled fallback |
| Accent | Nextcloud blue; option "Use Windows accent colour" | Nextcloud blue; option "Use system accent colour" | Nextcloud blue; option "Use system accent colour" (portal `org.freedesktop.appearance.accent-color`) |
| Light/dark | follows Windows (`QStyleHints::colorScheme`) | follows Plasma | follows `org.freedesktop.appearance.color-scheme` |

Every look supports light, dark and high contrast (Windows contrast themes). The look affects controls, chrome, icons
and spacing only. Screens and behaviour are the same everywhere.

### 6.4 Photo grid

- **Implementation:** `PhotoGrid` is a custom `QQuickItem`, not `GridView`:
  - it lays out sections and tiles itself from a compact model (the item count per day, row heights);
  - it draws tiles as scene-graph texture nodes, with a texture atlas or recycled textures;
  - it loads only the visible rows plus prefetch.
  It must scroll 100 000+ items smoothly with section headers, zoom levels and rubber-band selection. Build it as a
  spike in D0 and measure it against the budgets in §10. Use `GridView`/`TableView` only if the spike shows they meet
  the budgets.
- **Tiles:** square by default. An "Aspect ratio" mode fits each photo whole into its square cell (Apple §6.4). Zoom
  with Ctrl+scroll, Ctrl+plus/minus or a pinch on touchpads and touch screens, from 2 to 20 columns. The server's
  `gridDensity` gives the starting value.
- **Headers:** sticky month headers and day headers ("Today", "Yesterday", weekday names within the last week). Each
  header gets a select-all checkbox while selecting.
- **Date scrubber:** at the right edge, with year labels, covering the whole library.
- **Badges:** video duration, Live, favourite, stack count, shared album, offline, archived, "local copy" (a small
  check, only in a debug overlay).
- **Selection:**
  - click selects one; Ctrl+click toggles; Shift+click selects a range;
  - drag a rectangle starting between tiles, or with Ctrl held, to select a range;
  - arrow keys move, Shift+arrow extends, Ctrl+A selects all, Escape clears;
  - Space or Enter opens the viewer;
  - the context menu acts on the selection.
- **Drag and drop:** dragging photos out of the grid gives file URLs. Originals are fetched first, or the local copy is
  used; within a short delay, a progress dialog shows when downloads are needed. Dropping files or folders onto the
  window, an album or a folder uploads them there.

### 6.5 Design tokens

Centralised in `qml/Theme.qml` (singleton), filled by the active look:

- accent;
- tile spacing (2 px logical);
- corner radii (0 in the grid; the platform's radius for cards and dialogs);
- typography (the platform font: Segoe UI Variable on Windows, the system font on Linux; sizes follow the user's text
  scaling);
- colours for light, dark and high contrast.

### 6.6 Empty, loading and error states

Every view has:

- a first-load skeleton;
- an empty state with one helpful action ("Set up backup", "Create album", "Import from a camera");
- an offline banner when it shows cached data;
- an inline error with Retry.

When the server lacks a feature, the view shows an explanation instead of a broken screen.

### 6.7 Keyboard shortcuts (all platforms; the menus show them)

| Action | Keys |
|---|---|
| Search | Ctrl+F |
| Select all / clear selection | Ctrl+A / Escape |
| Open / close viewer | Enter, Space / Escape |
| Next / previous photo | → / ← |
| Zoom in / out / fit (viewer) | Ctrl+plus / Ctrl+minus / Ctrl+0; mouse wheel zooms in the viewer |
| Grid size | Ctrl+plus / Ctrl+minus in the grid |
| Favourite | F (also the period key) |
| Info panel | I (also Alt+Enter) |
| Rotate left / right | Ctrl+L / Ctrl+R (rotating the selection writes an edit recipe, §7.15) |
| Edit | E |
| Delete | Delete |
| Add to album | Ctrl+Shift+A |
| Slideshow | F5 in the viewer, Ctrl+F5 for the current context |
| Sync now | Ctrl+Shift+R |
| Copy (originals as files) | Ctrl+C |
| Paste (upload files from the clipboard) | Ctrl+V |
| Full screen | F11 |
| Undo / redo | Ctrl+Z / Ctrl+Y (Ctrl+Shift+Z) |
| New window | Ctrl+N |
| Settings | Ctrl+comma |

---

## 7. Features (v1)

Each feature has requirement ids for tests and PRs, the server features it needs ("Requires"), and its milestone (§13).
Constants of the client algorithms are in `extended-api §4.3–4.4`. Port them exactly, and port the web app's test cases
as parity tests (§11.1).

### 7.1 Timeline (Library) — D1

- **TL-1** Views: All, Photos, Videos, Favorites (a filter menu in the toolbar). The scope is that of the web timeline.
- **TL-2** Sorted by capture time, newest first. Grouped by month and by local calendar day. The capture time is shown
  in the photo's own time zone when the EXIF offset is known (`extended-api capture-local-time`).
- **TL-3** A memories strip at the top of the unfiltered Library (On this day, recent trips; §7.12).
- **TL-4** The filter bar and search (§7.7) apply to the timeline. An active filter can be saved as a smart album.
- **TL-5** Sync state in the toolbar (spinner, "Updated just now", offline). "Sync now" is available.
- **TL-6** **Stacks** (setting "Stack similar photos", default on): camera-marked bursts and shot variants (RAW+JPEG,
  `IMG_E1234`, `(edited)` …), following `extended-api stack-same-shot-variants` and Apple TL-6. A stack shows its
  leader with a count. The viewer has a strip of its members.
- **TL-7** Settings → Library → Timeline folders edits `photosSourceFolders` (a folder picker over the server's
  folders) and writes the server config. A change starts a re-index.

### 7.2 Viewer — D1

- **VW-1** Full-window viewer over the current context (timeline, album, place, person, search result).
  - ←/→, mouse wheel or trackpad scroll to page; zoom with Ctrl+wheel, double-click or pinch; drag to pan;
    Escape to close.
  - Filmstrip at the bottom (toggle with T). The grid position is kept when going back.
- **VW-2** Progressive loading (§5.5), video with the platform's standard controls (play/pause, seek, volume, full
  screen, speed), Live Photos.
- **VW-3** Toolbar: favourite, share, add to album, info, edit, rotate, delete. Its "More" menu:
  - archive;
  - export / save as;
  - open with (a local copy, via `QDesktopServices`);
  - show in folder (on the server, in Folders);
  - show in file manager (when a local synced copy exists);
  - edit date and location;
  - tags;
  - set as album cover;
  - remove from album;
  - show in Library;
  - copy;
  - print (`QPrinter`, a fit-to-page dialog).
- **VW-4** **Extract text** (**open**: the server's OCR provider is detected and listed in Settings › Advanced, but
  there is no Extract text panel yet, and Windows OCR is not built):
  - The server's TaskProcessing OCR (`core:image2text:ocr`) when available.
  - On Windows, else `Windows.Media.Ocr` on the shown image.
  - The text appears in a side panel and can be selected and copied.
  - Only the photo shown is analysed, on request, never in the background.
- **VW-5** **Slideshow** from the viewer, a selection, an album or a memory: crossfade or a gentle pan/zoom ("Ken Burns",
  off when the system asks for reduced motion), interval 2/3/5/10/20 s (default 3), loop, videos play to their end,
  full screen.
- **VW-6** **Full screen** (F11), with controls that hide after 2 s without mouse movement.

### 7.3 Selection actions — D1 (album and tag actions in their milestones)

- **Actions:**
  - favourite and unfavourite;
  - add to album;
  - share (§7.6);
  - export (§7.20);
  - delete (to the server's trash bin, confirmed with the count; when the trash bin is disabled, the dialog says the
    deletion is permanent);
  - archive;
  - edit date and location;
  - tags;
  - make available offline;
  - rotate.
- All writes go through the outbox with optimistic UI. Bulk operations run at most 5 requests at a time and report
  failures per item.
- **Undo** (Ctrl+Z and the Undo button of the confirmation toast) covers favourite, archive, remove from album, rotate
  and delete, with the rules of Apple §7.3: undoing a delete restores from the trash bin and puts the photos back into
  their albums.

### 7.4 Info panel — D1 (people and caption parts in D4)

A side panel (I key), not a dialog. Two aligned columns (label / value):

- the file name (renaming is allowed when the user owns the file);
- capture date and time with time zone;
- camera, lens, focal length, aperture, shutter, ISO, flash;
- dimensions and megapixels;
- file size and format;
- a small map with place and country;
- the path in Nextcloud (click → Folders);
- the owner of shared files;
- the albums containing the photo;
- tags;
- the people in the photo (face crops);
- the AI caption, if present;
- the edit state ("Edited · Revert to original").

EXIF comes from the server's metadata, else is read with Exiv2 from a local copy.

### 7.5 Albums — D2

Requires `photosDAV`. Wire formats: server-api §6, §7. Extended properties: `extended-api album-cover-and-description`,
`album-sort-order`.

- **AL-1** Album list: a grid of covers with title, count and date range. Sort by recently changed, name or date of
  photos (synced to `albumsSortOrder` when supported, else `settings.json`). The cover is `nc:cover`, else
  `album-covers.json`, else `nc:last-photo`.
- **AL-2** Album view: a header with cover, title, location, description, date range and collaborators. A photo grid
  sorted oldest or newest first. All children are loaded and rendered progressively.
- **AL-3** Create (name, location, description), rename, delete (confirmed; the photos are not deleted).
- **AL-4** Add photos:
  - from a selection, from drag and drop (from the grid, or from the file manager: upload and add), or from the album's
    "Add photos" picker (the user's own files only; explain why shared files can't be added);
  - `COPY` into the album. 409 means "already there".
- **AL-5** Remove from album. Not for items that came in through the album's filters.
- **AL-6** Filter-based albums (`nc:filters`): date ranges, places, name, and tags when supported.
- **AL-7** On extended servers: choose a cover, a description (≤ 2000 characters), comments (§7.6).
- **AL-8** "Make available offline" (§7.19). "Open in new window".

### 7.6 Sharing — D2

Port Apple §7.6 SH-1 to SH-7 with desktop UI:

- **SH-1** Collaborators on own albums (users and groups, sharee autocomplete). Warn when removing a user: their photos
  leave the album.
- **SH-2** A public link for an album: Copy, QR code (drawn by the app), Remove.
- **SH-3** Albums shared with the user: add own photos, remove own photos, leave the album (with a warning).
- **SH-4** **Quick share** of a selection: an album "Shared on <date>" with a link, the link copied to the clipboard and
  shown in a dialog. The steps are rolled back on failure (`extended-api quick-share-selection`).
- **SH-5** Album comments when `albumComments` is available.
- **SH-6** **Public album viewer:** open a public link (pasted, from a deep link or from the command line) anonymously.
  Read-only grid, viewer, slideshow, download. No account needed.
- **SH-7** **Share through Nextcloud** (photos and folders, OCS Files Sharing API): users, groups, federated users,
  email, Teams, Talk conversations (as `capabilities.files_sharing` allows). Links with password, expiry date, label,
  "hide download". Existing shares are listed and can be changed. Several photos at once: one share per photo and
  recipient (email recipients are left out), or Quick share for one link.
- "Share" in the toolbar opens a menu: Quick share link, Share with people…, Copy files, and on Windows the system's
  share dialog (`DataTransferManager`, with the originals as files). Linux has no common share sheet; the menu
  offers "Copy files" and "Show in file manager".

### 7.7 Search, filters and smart albums — D4 (basic filter menu in D1)

- **SR-1** One search field with suggestion groups: Places, People, Tags, Dates, Albums, and free text (file name,
  caption when searchable). Matching ignores diacritics and case; prefix matches come first; at most 6 per group.
  Typed years and month names become date ranges (`extended-api unified-photo-search`). Suggestions come from the
  local store.
- **SR-2** Chosen suggestions become filter chips: AND between kinds, OR within a kind. Filtering runs **locally** on
  the index.
- **SR-3** Free text searches the local FTS index: names, places, captions, tags, people, album titles, folder paths.
- **SR-4** **Ask your photos** (natural language → filters, never an answer text): only through the server's
  TaskProcessing `core:text2text`, as the web app does (`extended-api ask-your-photos`). Hidden when the server has no
  provider.
- **SR-5** **Smart albums:** "Save as smart album" from the active filters. Saved to the server's `smartAlbums` config
  where supported (shared with the web app), else to `smart-albums.json` (§5.7, shared with the Apple app). A simple
  rule editor in v1: All/Any/None of person, place, tag, album, media type, favourite, date range, folder, file name,
  camera.

### 7.8 Places and map — D4

- **PL-1** Places list (requires `places`): a grid of place covers with counts. Grouped by country when `placeCountry`
  is available (country names from `QLocale`), else flat, sorted by count.
- **MP-1** **Map** (works on every server, from the GPS data in the index):
  - Qt Location `Map` with the `osm` plugin and a custom tile URL. The default is `https://tile.openstreetmap.org/`,
    sent with the app's User-Agent and the required attribution. Tiles are cached on disk (OSM tile usage policy:
    no bulk prefetching, honour cache headers).
  - The tile URL can be changed in Settings → Map, for example to a company's tile server.
  - Clustering is done by the app: grid cells summed in the database (power-of-two degrees, a 16th to an 8th of the
    visible span, Apple MP-1), drawn as `MapQuickItem` thumbnails with counts.
  - A click on a cluster shows its photos. A "Photos in this area" panel shows the photos of the visible region.
  - A time range control (two month sliders).
- **MP-2** From the info panel, the photo's location opens the map centred there.

### 7.9 People — D4

Requires `recognize` and an API key, as in Apple §7.9:

- **PE-1** Getting the key: companion S4 → initial-state scrape (`recognizeApiKey`, refreshed after 20 h or on 403) →
  no key needed when the admin turned the requirement off. If none works, the People screen explains it and links to
  the admin docs.
- **PE-2** List sorted by number of photos, with face-cropped covers. Unnamed clusters show "Add name".
- **PE-3** Person view; rename; merge into another person; "Not this person"; move photos to another person; create a
  person; delete a person.
- **PE-4** Unassigned faces, with an assign flow.
- **PE-5** Detection children are addressed as `<detectionId>-<filename>`.

### 7.10 Tags — D4

Requires `systemtags`. List tags used on images, with counts and covers, and their content. Assign, remove and create
tags from the info panel and the selection menu (through the outbox). Tag memberships are copied into the store for
search and offline use (Apple §7.10).

### 7.11 Folders and Shared with you — D4

Browse the server's folders that contain media (within 4 levels), with a mosaic of up to 4 photos per folder
(server-api §8, both JSON shapes). `.nomedia` and `.noimage` are respected. "Shared with you" lists received shares and
group folders. Files dropped onto a folder are uploaded into it.

### 7.12 Memories and On this day — D4

All computed locally over the whole index (`extended-api memories-trip-titles`, `timeline-memories-strip`):

- **ME-1** On this day: ±3 days around today in each of the last 20 years.
- **ME-2** Trips: gaps over 2 days split them; clusters of ≥ 8 photos; titles from the most frequent places.
- **ME-3** Year recap: the newest year with ≥ 30 photos, 60 highlights.
- **ME-4** The memory player is the slideshow (VW-5) with a title card. "Save as album" and "Share as link" (Apple
  ME-4). No music in v1.

### 7.13 Archive — D4

- Archive moves the file to `/.archive/<original path>` (`extended-api archive`); unarchive moves it back. Same
  convention as the web and Apple apps. Own files with delete permission only.
- Archived items are left out of the timeline, memories, map and search.
- **Opening the Archive always asks for authentication** (§8.3), every time it is opened. It locks again when the window
  loses focus for more than one minute or when the app is minimised to the tray.

### 7.14 Recently deleted — D4

Requires `files.undelete`. Lists trashed media, newest deletion first, with the days remaining where the server tells
them. Restore, delete permanently, empty (confirmed). Authentication is required to open it, as for the Archive.

### 7.15 Editing — D5

**Non-destructive, compatible with the Apple app.** Read `EDIT-FORMAT.md` in full before starting.

- **ED-1 Recipes:**
  - Read and write `/.nextcloud-photos/edits/<fileId>.json` with the sync rules of `EDIT-FORMAT.md` §2 (If-Match /
    If-None-Match, last `updatedAt` wins on 412, pull by the folder's ETag).
  - Stored in `editRecipe` and queued through the outbox, so editing works offline.
  - Unknown keys are kept: read-modify-write the JSON object.
- **ED-2 Versions:**
  - The app knows **versions 1 and 2** (owner, 2026-12-03). It shows and edits recipes of both, and writes version 2
    only when a recipe uses a version-2 tool.
  - For a recipe of version 3 or newer, the photo shows the original with a small "Edited on another device" badge.
    The editor says "This edit was made with a newer version of Nextcloud Photos". It offers "Revert to original" (after
    a confirmation) but never overwrites the recipe silently.
- **ED-3 The editor** (a full-window mode), with the tools of recipe version 1 (the version-2 tools — curves, the colour
  mixer, masks, remove objects, presets, RAW and Live Photo panels, batch apply — are implemented ahead, §14 R1):
  - geometry: crop (free, original, square, 4:3, 16:9, 3:2, with an aspect lock), rotate 90°, straighten ±45°, flip;
  - auto-enhance;
  - adjustments: exposure, brightness, contrast, highlights, shadows, saturation, vibrance, warmth, tint, sharpness,
    vignette;
  - filters: vivid, vivid warm, vivid cool, dramatic, mono, silvertone, noir;
  - before/after (hold B or the button), undo and redo, reset;
  - Done saves the recipe.
- **ED-4 Rendering** (`src/edit`), in the exact order of `EDIT-FORMAT.md` §4.1 (all steps of versions 1 and 2):
  - A GPU path (a Qt Quick `ShaderEffect` / RHI shader chain) for the live preview and the grid. A CPU path (the same
    formulas in C++, multithreaded) for full-resolution export and tests.
  - Geometry is exact (§4.8).
  - Adjustments follow the formulas of §4.2.
  - Filters approximate Core Image's photo effects with tables measured from Core Image on the owner's Mac and fitted
    to the Apple app's output (`src/edit/EditFittedData.cpp`, made by `tools/fit-tables.py` from the golden renders of
    `tools/golden-renders/`, run on macOS). They are checked in with the scripts, so they are reproducible.
  - Auto-enhance is the app's own classic algorithm: histogram-based exposure, contrast, white balance and
    saturation. Its result is computed when the user turns it on and is **not** written into the recipe beyond
    `autoEnhance: true`. It may look different from the Apple app's result, which is acceptable and expected.
  - **Visual parity test:** golden images rendered by the Apple app for a set of recipes. They are generated on the
    Mac, checked in, and compared with a perceptual tolerance (ΔE2000 mean < 2 for geometry and adjustments, < 5 for
    filters).
- **ED-5 Where edits show:**
  - Grid tiles, the viewer, slideshows, memories and exports render the recipe on top of the server preview or
    original.
  - Rendered tiles are cached keyed by (fileId, etag, recipe hash, bucket).
  - Export offers "Edited" (default) or "Original".
- **ED-6** "Revert to original" deletes the recipe (with `If-Match`).
- **ED-7** "Save as copy": writes `<name> (edited).<ext>` next to the original (JPEG, or HEIC when the original is
  HEIC — HEIC encoding is **open**, copies are JPEG (PNG for PNG originals) today; EXIF, GPS and dates kept,
  orientation reset) and adds the copy to the same own albums. "Apply edits to the file" follows `EDIT-FORMAT.md` §6
  exactly (the version label "Original (Nextcloud Photos)", then the PUT with `If-Match`). Both are in the editor's
  "More" menu.
- **ED-8 Metadata editing** (requires `metadataEdit`, Nextcloud ≥ 35):
  - Capture date and time, and location, for one or many photos.
  - Date modes: keep, shift by ±days/hours/minutes (intervals are kept), or set an absolute value. Location: a map
    picker with place search, or remove.
  - Sent as PROPPATCH per file, 4 at a time, with errors reported per file.
  - On older servers, the menu item explains that a newer server is needed.

### 7.16 Manual upload — D2

- **Sources:** Upload… (a file dialog; through the portal in Flatpak), dropping files or folders onto the window, an
  album or a folder, and pasting files (Ctrl+V).
- **Destination:** the Photos upload folder `photosLocation` (default `/Photos`; created if missing; a warning if it is a
  received share), or the current folder in Folders, plus an optional album.
- Upload the **originals unchanged**. Set `X-OC-MTime` to the file's capture time (EXIF via Exiv2, else the file's
  modification time) and `X-OC-CTime`. Send `OC-Checksum: SHA256:<hex>`.
- Pair Live Photos (the same base name, a `.HEIC`/`.JPG` with a `.MOV` and matching content identifier, or Google's
  motion photos as they are) and link them with PROPPATCH `nc:metadata-files-live-photo` after both uploads.
- Where `metadataEdit` is available and the server extracted no capture time or GPS, PROPPATCH them from the local
  EXIF.
- **Chunked upload v2** above 10 MB (`X-NC-WebDAV-Auto-Mkcol: 1`, parallel chunks up to
  `files.chunked_upload.max_parallel_count`). Uploads resume after a restart: the queue is kept per account (table
  `uploadJob`), unfinished uploads go on when the account opens again, failed ones stay listed for Retry, and a file
  that is gone by then is a failed upload. Quitting while uploads run asks first.
- **Name collisions:** " (2)", " (3)" … Never overwrite.
- **Progress:** in the toolbar and in a Transfers panel (pause, cancel, retry per item). Transfers continue when the
  window is closed to the tray.

### 7.17 Backup — D3

Optional and off by default. It covers **watched folders** (§7.17.1) and **device import** (§7.18). Both use the same
ledger, the same duplicate protection and the same upload queue.

#### 7.17.1 Watched folders

- **Setup** (Settings → Backup, also offered in the empty Library):
  - choose the account;
  - add folders (the Pictures folder is suggested, plus the OneDrive Pictures/Camera Roll folder on Windows when it
    exists);
  - choose the destination;
  - choose the options.
  A first **reconciliation pass** runs before any upload and shows "4 210 photos are already on your server · 312 will
  be uploaded · Details". Uploads start after the user confirms.
- **Destination:** default `<photosLocation>/<computer name>/<watched folder name>/<relative path>`. The folder
  structure is kept, because people organise folders on PCs. Option: "Sort by date" (`yyyy/MM`). The destination must
  be inside the timeline folders, or the app offers to add it to them.
- **What:** photos and videos (each can be turned off), RAW files, and optionally XMP sidecars (off). Hidden files,
  temporary files (`~$*`, `.tmp`, `*.part`, `.crdownload`, `Thumbs.db`, `desktop.ini`, `.DS_Store`) and the app's own
  cache folders are skipped. Folders with `.nomedia` are skipped.
- **Watching:**
  - the OS's native watcher (`ReadDirectoryChangesW` on Windows, inotify on Linux), plus a full rescan at start and
    every 6 hours;
  - on Linux, when the inotify watch limit is reached, the app falls back to rescans every 30 minutes and says so in
    Settings;
  - a new or changed file is uploaded once it has been unchanged for 10 seconds and is not locked by another process.
- **Changed files:**
  - a backed-up file that changes locally (for example edited in another app) replaces the server copy, but only
    while the server copy is unchanged since the app's upload (`If-Match` with the ledger's ETag); the old content
    stays in the server's file versions;
  - otherwise the new content is uploaded as `name (2).ext`;
  - option: "Upload changes to backed-up files" (on).
- **Deleting locally never deletes on the server.** Backup only adds.
- **Moved or renamed** local files are recognised by content hash and are not uploaded again.

#### 7.17.2 Conditions

| Option | Default |
|---|---|
| Pause on metered connections (`QNetworkInformation::isMetered`; Windows cost API) | on |
| Pause on battery | off; "pause below 20 % battery" on |
| Pause when the battery saver / power saver is on | on |
| Upload bandwidth limit | none (setting: KB/s) |
| Run only at certain hours | off |
| Pause while a full-screen app runs (Windows `SHQueryUserNotificationState`) | on |

#### 7.17.3 Ledger

`backupItem(sourceKind (folder/device), sourceId (watched folder id or device id), relativePath, size, mtime,
contentHash (SHA-256), captureTime, state, serverPath, serverFileId, serverEtag, matchedBy, attempts, lastError,
updatedAt)`.

- **States:** `pending → hashing → reconciling → matched | queued → uploading → uploaded | failed | skipped`.
- `matchedBy` ∈ `ownUpload | serverHash | serverTimeSize | serverTimeName | destination | syncClient | user`.
- The hash is computed once per (path, size, mtime) and kept.

#### 7.17.4 Duplicate protection (the core requirement)

A file is uploaded only when **none** of these layers finds it on the server already:

1. **Own ledger:** uploaded or matched before (by source, path, size and mtime), or **the same content hash** anywhere
   in the ledger of this account. This also catches moved files and copies in several watched folders.
2. **Server hash** (companion S3, when present): look up SHA-256 hashes in batches of 200.
3. **Reconciliation by time** (always available, Apple §7.18.4 layer 4):
   - for a batch of up to 200 files, one SEARCH over the whole user home for media whose
     `nc:metadata-photos-original_date_time` or `d:getlastmodified` lies within the batch's time span ± 2 s;
   - then match locally with the Apple table: exact (capture second and byte size), probable (capture second and the
     4-digit number of the file name), probable converted (capture second and pixel size, one candidate on each side),
     shifted EXIF time (whole hours, ≤ 14 h, plus the name number).
   - The capture time comes from EXIF (Exiv2). Files without EXIF use the modification time.
4. **Destination check:** before each PUT, `PROPFIND` the destination. The same size means matched. A different size
   means the file is uploaded as `name (2).ext`. Backup never overwrites a file it didn't upload itself.
5. **Sync-client check** (§5.6): a file whose path is inside a sync folder of the backup account is never uploaded by
   Photos.

The result of the first pass is shown and reviewable. A skipped item can be force-uploaded from the details list.

#### 7.17.5 Backup UI

- **The Backup and import screen:**
  - the state: Up to date / Uploading 12 of 340 / Paused: metered network / Error;
  - progress and the current item;
  - per-folder rows with counts;
  - "Not backed up yet" (local thumbnails, failed items with reasons);
  - pause and resume, "Back up now".
- **The sidebar's account row and the tray** show the same state.
- **Local photos that are not yet backed up do not appear in the Library** in v1. The Library shows server content
  only. This is on the roadmap (§14, Apple §21.1).

#### 7.17.6 Rules with the sync client

- A watched folder inside a sync folder of the backup account can't be added. The app says "The Nextcloud desktop
  client already uploads this folder".
- If the backup destination is synced down by the client, the setup shows a note: the backed-up photos will also be
  downloaded to `<local path>` by the desktop client.

### 7.18 Import from cameras, memory cards and phones — D3

- **Detection:**
  - Memory cards and cameras that mount as drives are found through volumes with a `DCIM` folder (DCF). Windows: the
    `WM_DEVICECHANGE` notification plus a volume scan. Linux: UDisks2 over D-Bus, else `QStorageInfo` polling.
  - Cameras and phones over PTP/MTP: on Windows through **Windows Portable Devices (WPD)**, on Linux through
    **libgphoto2**. The device's serial number or volume id identifies it.
  - iPhones appear as PTP devices once the user trusts the computer (Windows needs Apple's device driver, from Apple
    Devices or iTunes; the app links to it when an iPhone is seen without a driver). Android phones need "File
    transfer" or "PTP" mode. The app says so when the phone is in "Charging only".
- **When a device appears:**
  - a tray message "Import photos from <device>?" (with an option per device: always ask / always import / ignore);
  - and an "Import" entry in the sidebar while it is connected.
- **The import screen** looks like Windows Photos' import:
  - a grid of the device's photos and videos, grouped by date;
  - items already imported or already on the server (ledger and §7.17.4 matching) are marked and not selected;
  - "Select all new" is the default.
- **Options:**
  - destination (default `<photosLocation>/<yyyy>/<MM>`; options as in Apple §7.18.2: none / year / year-month /
    year-month-day; or per import: "New folder named …");
  - add to album (new or existing);
  - **keep a local copy** in a folder on the PC (off; when on, default `Pictures/<yyyy>/<MM>`);
  - **delete from the device after import** (off; only items whose upload was verified by size and checksum; asks
    once more).
- Files are copied to a staging folder in the app's cache first, then uploaded through the backup queue. The device can
  be unplugged as soon as staging is complete; the screen says when.
- **Live Photos** from iPhones (`IMG_1234.HEIC` + `IMG_1234.MOV`) are paired and linked as in §7.16. RAW+JPEG pairs are
  uploaded as they are; the server and app stack them.
- **Inside Flatpak:** PTP/MTP needs USB access: libgphoto2 opens the USB device nodes (`/dev/bus/usb`) itself. The
  manifest uses `--device=all`, as other photo-import apps on Flathub do. Flatpak's narrower `--device=usb` needs
  Flatpak 1.15.11 or newer on the host, which Ubuntu 24.04 (Flatpak 1.14) lacks; switch to it when every supported
  distribution has it. Document this in the Flathub listing.

### 7.19 Offline — D2

- The whole metadata index and its collections are always available offline (read-only browsing; writes wait in the
  outbox).
- Thumbnails: whatever is in the preview cache.
- **Make available offline:** an album, a person, a place, a smart album or a selection.
  - Originals (or, as a setting, 4096 previews) are downloaded into the app's data folder, unless a local synced copy
    exists (§5.6).
  - The pin stays in sync: new photos are downloaded, removed ones are deleted locally.
  - A badge shows on tiles and albums.
- **Settings → Storage:** the cache size and limit, the offline items with their sizes, the location of the offline
  folder (movable, for example to a larger drive), "Remove all offline files", "Clear cache".

### 7.20 Export, copy, open with — D2

- **Export…** (selection, album, viewer):
  - choose a folder;
  - originals or edited versions (§7.15);
  - optional conversion to JPEG (quality 90) for HEIC/RAW;
  - the file name pattern: the original name (default) or the date;
  - "Include Live Photo videos".
  Capture date, GPS and EXIF are kept. Progress is shown and the export can be cancelled.
- **Copy** (Ctrl+C) puts the originals on the clipboard as files (`text/uri-list` plus the platform's file list, at
  most 100 items). The files are fetched first.
- **Open with…** opens the local copy in another app (`QDesktopServices`, the Windows "Open with" dialog via
  `SHOpenWithDialog`).
- **Set as desktop background** (Windows `IDesktopWallpaper`; KDE and GNOME through D-Bus/portal) — D5.

### 7.21 Duplicates and Clean up — D5

- **Duplicates:** groups by `size + captureTime + width×height` over the whole index (`extended-api duplicates-view`).
  A review per group: keep the best (the user can change the choice), delete the rest, with the album warning of
  Apple §7.15.
- **Clean up:** screenshots, screen recordings, large videos (> 100 MiB), using the patterns in
  `extended-api free-up-space`. Sorted by size; bulk delete with the total size.
- Both live on one "Duplicates and Clean up" screen.

### 7.22 Settings — D1 (grows per milestone)

- **Library (server, shared with the web app):** timeline folders, upload folder, grid size, album sort orders.
- **Appearance:** look (automatic / Windows / KDE / GNOME), theme (system / light / dark), accent (Nextcloud /
  system), square tiles or aspect ratio, stack similar photos, play Live Photos on hover.
- **Backup and import:** §7.17, §7.18.
- **Start and tray:** start with the session, keep running in the tray when the window is closed.
- **Privacy and security:** app lock and its timeout (immediately, 1, 5, 15 minutes after the window loses focus, or
  when the screen locks), changing the PIN (Linux), trusted certificates, the client certificate.
- **Storage:** §7.19.
- **Map:** the tile server.
- **Accounts:** add, switch, remove, sign out.
- **Advanced:** logging, export diagnostics, rebuild the index, the server features list, "Use the desktop client's
  local copies" (on).
- **About:** version, licences of all dependencies, the source code link, privacy.

---

## 8. Security and privacy

### 8.1 Credentials

- App passwords, client-certificate passwords and the app PIN's verifier are stored only through QtKeychain:
  - Windows: Credential Manager;
  - Linux: Secret Service or KWallet;
  - Flatpak: the Secret portal or Secret Service through `--talk-name=org.freedesktop.secrets`. Test both GNOME and
    KDE.
- When no keychain is available on Linux, the app refuses to store the password and explains how to install or unlock
  one. It never falls back to a plain-text file.
- Credentials never appear in logs, the database, settings files or command lines.

### 8.2 Transport

- TLS everywhere. http only after an explicit user choice, with a warning.
- Certificate handling as in §5.1.4.
- Public album access sends no account credentials.

### 8.3 App lock and protected views

- **App lock (optional):**
  - Windows: Windows Hello (`UserConsentVerifier` through `IUserConsentVerifierInterop` with the window handle), which
    falls back to the Windows PIN.
  - Linux: an app PIN of 4–12 digits or a password, verified with PBKDF2-SHA256 (`QPasswordDigestor`, 310 000
    iterations, random salt, stored in the keychain). After 5 wrong tries the wait grows (30 s, 1 min, 5 min …).
- **While locked:** no content of the account is shown in any window. The window shows a lock screen, and the tray menu
  shows no thumbnails.
- **The Archive and Recently deleted always need authentication** (Windows Hello / the PIN), even without app lock.
  Without an app PIN on Linux, the first visit asks to set one.
- **Forgotten PIN:** the user can remove the account's local data and sign in again. Nothing on the server is affected.

### 8.4 Local data

- The app's data lives in the user's profile:
  - Windows: `%LOCALAPPDATA%\nextcloud-photos`;
  - Linux: `$XDG_DATA_HOME/nextcloud-photos` and `$XDG_CACHE_HOME/nextcloud-photos`;
  - Flatpak: its own `~/.var/app/…`.
- These folders are not world-readable (Linux `0700`). No extra encryption at rest: the OS account and disk encryption
  protect them.
- The initial-state scraper only reads `initial-state-photos-*` inputs and discards the rest of the page.

---

## 9. Accessibility and localisation

### 9.1 Accessibility

- Every control has an accessible name and role (Qt Quick `Accessible`). Screen readers: Narrator and NVDA on Windows,
  Orca on Linux.
- Grid tiles are announced as "Photo, <date>, <place>", or with the AI caption when present. The viewer announces
  "3 of 120". Section headers are reachable as headings.
- The app is fully usable with the keyboard, with a visible focus ring everywhere.
- High contrast themes on Windows; text scaling (Windows "Text size", the Linux font DPI) is respected everywhere except
  inside grid tiles.
- Reduced motion (Windows "Animation effects" off, GNOME `enable-animations` false, KDE animation speed 0): crossfades
  instead of zoom transitions, no Ken Burns.
- All screens work at 100–300 % scaling and with fractional scaling.
- Checked per milestone with the platform's accessibility tools (Accessibility Insights on Windows, Accerciser on
  Linux).

### 9.2 Localisation

- Qt Linguist `.ts` files, English source strings, with plurals (`%n`).
- Translations come through **Nextcloud's Transifex** with the other Nextcloud clients. Nextcloud's translation bot
  syncs them (set up with the Nextcloud team, §15).
- Right-to-left layouts (`LayoutMirroring`) are tested with Arabic and Hebrew.
- Dates, numbers and sizes use `QLocale`. Country names come from `QLocale::territoryToString` (localised where Qt
  allows, else from a CLDR table shipped with the app).
- No string concatenation for sentences. Every user-visible string goes through `qsTr`/`tr` with a translator comment
  where the context is unclear.

---

## 10. Performance budgets

Measured on a mid-range laptop (4 cores, 16 GB RAM, SSD, integrated GPU, 1080p at 125 %) with a 100 000-item library:

| Metric | Budget |
|---|---|
| Cold start → cached timeline visible | < 1.5 s |
| Grid scrolling (mouse wheel, scrubber drag, keyboard) | no dropped frames at 60 Hz; at 120 Hz on capable screens; during fast scrubbing, tiles show the blurhash, then the preview |
| Click → viewer shows the 1024 preview (cached) | < 150 ms; uncached on a LAN < 600 ms |
| Initial index of 100 000 items on a LAN | first screen < 3 s; complete < 10 min; the app is usable throughout |
| Incremental sync with no changes | 1 request per source root, < 500 ms |
| Memory while scrolling the whole library | < 800 MB working set |
| Local search and filtering over 100 000 items | < 100 ms |
| Map with 50 000 geotagged photos | clustering < 200 ms per change of the region |
| Idle in the tray with backup on and nothing to do | < 1 % CPU, < 150 MB working set |
| Backup hashing | ≥ 200 MB/s on an SSD, lowest thread priority, never makes the UI stutter |

Benchmarks for the store queries and the domain algorithms run on a synthetic 100 000-item index (`tests/bench`).

---

## 11. Testing

### 11.1 Automated

- **Unit tests** (Qt Test) for every module. The `domain` module gets **parity tests** that port the web app's spec cases
  (memories, stacks, day grouping, duplicates, clean-up, search suggestions) so the same input gives the same groups as
  the web and Apple apps.
- **XML tests:** request builders are compared with golden bodies from the reference docs. Parsers are tested with
  captured responses (`tests/fixtures/<server>/`).
- **Edit recipe tests:** parsing and writing per `EDIT-FORMAT.md` (unknown keys kept, versions, clamping), plus the
  visual parity test of ED-4.
- **Backup matcher tests:** fixtures with bursts, Files-style names, JPEG-converted copies and shifted EXIF times.
  Assert no duplicate uploads and no missed uploads.
- **Integration tests** (**open**; opt-in through `NCP_IT_SERVER`, `NCP_IT_USER`, `NCP_IT_PASSWORD`; never commit
  credentials) against:
  - a **stock** server (upstream Photos of the release), to verify every fallback;
  - a **Nextcloud 33** server, the oldest supported version;
  - an **extended** server (all extended Photos features, the test library).
- **QML tests:** `test_qml_components` (Qt Quick Test, `tests/qml/tst_*.qml`) instantiates the shared components
  that stand alone and checks their properties and accessible names; `test_app_routes` runs the built app offscreen
  against the in-process server, opens every route through the automation interface (§11.3), runs the accessibility
  audit on the core pages and fails on QML errors in the app's output. Tests of the screens' logic are **open**.
- **One script runs everything:** `scripts/check.sh` runs clang-format on the changed lines (`git clang-format`; most
  of the code predates the checked-in `.clang-format`) and clang-tidy on the changed files, when they are installed;
  the build with warnings as errors (`cmake --preset dev-debug`); the qmllint ratchet (§12); the unit tests; REUSE
  (when `reuse` is installed); a well-formedness check of the translation files; and the version check. It runs on
  macOS and Linux; `scripts/check.ps1` does the format, build, clang-tidy, test, REUSE and translation steps on Windows
  (MSVC, vcpkg). Both exit non-zero when a step fails, and both end by listing the steps that ran and the steps that
  were skipped for a missing tool (in CI a missing tool is a failure). Details: `docs/TESTING.md`.
- **CI** (kept, owner 2026-12-03): `.github/workflows/build.yml` runs `check.sh`'s build and tests on Linux and macOS
  and the same preset's build and tests on Windows on every push and pull request, starts the built app once
  (`--self-test`), and adds a lint job (format, clang-tidy), a Linux job under AddressSanitizer and
  UndefinedBehaviorSanitizer, the Windows-only tests on a real desktop session, an installed-app job (MSI install,
  tray, screen saver, self-update to a newer MSI) and REUSE. Every PR states where its checks passed (CI,
  or `check.sh` on the Mac / Windows VM / Linux VM or devel when Actions is unavailable).

### 11.2 Environments

| Where | Purpose |
|---|---|
| **The owner's Mac** (development build, §3.4) | daily development, unit and integration tests, UI work. Local Nextcloud test servers run there (at the time of writing: an extended dev server on `localhost:8089` with a test library, an extended server on `:8091`, a stock-Photos server on `:8093`; check that they are up and ask the owner when they are not). |
| **Windows 11 VM** on the Mac | the Windows build (MSVC, vcpkg), Fluent look, Windows Hello (PIN), WPD import (USB passthrough), MSI installer tests, Narrator. On Apple silicon this is Windows 11 on ARM. Develop and test natively there (ARM64 build), and test the x64 release build under emulation. |
| **Linux VM** on the Mac | KDE Plasma and GNOME sessions on Wayland, the Flatpak build and install, tray/StatusNotifier, Secret Service, gphoto2 import (USB passthrough), Orca. |
| **devel server** (`ssh root@devel`, Ubuntu) | headless Linux builds and tests under Xvfb, long-running sync and backup tests against the devel Nextcloud. Use a dedicated working folder there. Never touch the devel Nextcloud's own data except through a dedicated test user. |

Setting up the VMs (which hypervisor, USB passthrough, shared folders) is to be documented in `docs/TESTING.md`
(**open**; the file covers the automatic checks so far). The owner provides the VMs or approves their creation.

### 11.3 Seeing the UI without taking over the owner's screen

The owner uses the Mac while agents work. **Never send synthetic mouse or keyboard input to the owner's desktop.**
Instead, the app has an **automation interface**: a second launch with `--automation "<command> [argument]"` hands the
command to the running instance through the single-instance socket (§4.4) and prints its answer (`ok …` or
`error: …`). The commands live in `src/ui/qml/Automation.qml` and `OverlaysAutomation.qml` (and `screenshot` in
`main.cpp`). Among them:

- `navigate <route>`;
- `select <index>`, `select-all`;
- `viewer <index>`, `close-viewer`;
- `state` (the current screen, counts, sync state);
- `screenshot <file>` (renders the window offscreen with `QQuickWindow::grabWindow`, so the screen can be locked or
  covered);
- `resize <w>x<h>`;
- `look <windows|kde|gnome>`;
- feature commands for the tours (backup, editor, films, updates, tray …).

UI tours for screenshots and checks use this interface. Debug builds always answer. **Release builds answer only when
the running app's environment has `NCP_AUTOMATION=1`** (owner, 2026-12-03); otherwise they reply
`error: automation is off`. CI uses this to check the installed app (tray, updater).

### 11.4 Manual test plan

A checklist per platform (to be written as `docs/test-plan.md`; **open**, until then this list is the plan):

- light, dark and high contrast; 100 %, 150 % and 200 % scaling;
- screen readers; keyboard only;
- a large library; a slow network; offline;
- the server in maintenance mode; an expired app password; remote wipe;
- with and without the desktop client (also with virtual files on);
- a camera, a memory card, an Android phone and an iPhone.

---

## 12. Engineering conventions

- Small PRs, one feature or fix each, against `main`, stacked when they depend on each other. Never push to `main`
  directly.
- Conventional commit subjects (`feat(timeline): …`, `fix(backup): …`). DCO sign-off (`Signed-off-by:`).
- An SPDX header in every source file:
  `SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors`,
  `SPDX-License-Identifier: GPL-2.0-or-later`. The project is REUSE-compliant.
- Formatting: `clang-format` (checked-in config), `qmlformat` for QML. Linting: `clang-tidy` (checked-in config),
  `qmllint` with no warnings. Until the existing warnings are fixed, `scripts/qmllint-ratchet.sh` holds the line: no
  category may have more warnings than its checked-in baseline (`docs/TESTING.md`).
- **Reusing desktop-client code** (GPL-2.0-or-later): allowed. Keep its copyright lines and note the source file and
  commit in a comment.
- **Never copy code from the Apple app's repo as such** (it is Swift, and MIT). Port the algorithms, constants and
  tests described in the reference docs.
- `docs/STATUS.md` records per requirement id what is done, verified where, and open. Update it in every PR.
- Server-side work for `SERVER-COMPANION.md` items is not part of this project. If a feature needs it, write it down in
  `docs/STATUS.md` and tell the owner.

---

## 13. Milestones (v1)

Each milestone ends with:

- all its requirements implemented;
- `scripts/check.sh` green on the Mac, Windows and Linux;
- the manual test plan items for it done on Windows and Linux against the extended and the stock test server;
- screenshots of the new screens in all three looks (through §11.3);
- a short demo note in `docs/STATUS.md`.

The owner decides on merging each milestone.

**State on 2026-12-03** (the code is the v1 base; details and evidence in `STATUS.md`):

| Milestone | State | Open v1 items |
|---|---|---|
| D0 Foundation | built | `Brand` type (§4.9); `docs/ARCHITECTURE.md`; QML tests and `NCP_IT_*` integration tests (§11.1) |
| D1 Browse and view | built | — |
| D2 Albums, sharing, upload, offline | built | `album-covers.json`, `settings.json` (§5.7) |
| D3 Backup and import | built | Background-portal autostart in the Flatpak (**in progress**); GNOME without a tray: detection and explanation (§4.4) |
| D4 Discover | built | Extract text: the panel, server OCR and Windows OCR (VW-4) |
| D5 Edit and tidy | built | HEIC encoding for "Save as copy" (ED-7) |
| D6 Release | partly | Mica backdrop (§6.3); signing, winget submission, Flathub submission (§15); translations (Transifex, §15) |

Roadmap items that are already built are listed in §14.

### 13.1 D0 — Foundation

- **Repository:** `nextcloud/photos-desktop` (with its history, §2), CMake, presets, the module layout (§4.1), licences,
  REUSE, `.clang-format`/`.clang-tidy`, `scripts/check.sh`, CI.
- **Docs:** this spec is `docs/SPEC.md` in the repo, next to `docs/reference/`. Keep it up to date in every PR that
  changes a decision.
- **Code:**
  - `Brand`;
  - logging;
  - the store wrapper, the schema and migrations;
  - the HTTP/DAV/OCS clients with the XML builders and parsers;
  - Login Flow v2, login links, self-signed trust, client certificates;
  - accounts (add, switch, remove with revocation, wipe);
  - QtKeychain;
  - the user agent;
  - feature detection, including the initial-state scraper;
  - the desktop-client discovery (accounts only);
  - single instance;
  - the empty app shell with the sidebar, the three looks, the Settings skeleton;
  - the automation interface;
  - the **PhotoGrid spike** with a synthetic 100 000-item model, measured against §10.
- **Accept:** log in to the extended server, a Nextcloud 33 server and a self-signed server on Windows, Linux (KDE and
  GNOME) and the Mac dev build. Settings → Advanced shows the detected features correctly for each. The grid spike
  meets the scroll budget on the Windows VM and on the Linux VM.

### 13.2 D1 — Browse and view

The index sync (initial, incremental, reconciliation), the timeline with stacks, the preview cache, the viewer with
video and Live Photos, the info panel, the selection actions (favourite, delete with undo, archive), the filter menu,
the local copies from the desktop client (§5.6), the tray icon (sync state only), Settings → Library / Appearance /
Accounts.

**Accept:** a 100 000-item synthetic server library meets §10. The test library browses offline after a sync.

### 13.3 D2 — Albums, sharing, upload, offline

Albums (AL-1 to AL-8), sharing (SH-1 to SH-7), the public album viewer, manual upload with chunking and Live Photo
pairing, drag and drop in both directions, export, copy and open-with, the Transfers panel, offline pins, Settings →
Storage.

### 13.4 D3 — Backup and import

Watched folders, the ledger, duplicate protection (all five layers), conditions, the Backup screen, the tray menu with
backup controls, starting with the session (registry, XDG autostart, the Background portal), camera, memory-card and
phone import (WPD, gphoto2, mounted cards), staging, delete after a verified import.

**Accept:** the backup matcher's fixture suite passes. A watched folder of 5 000 photos, half of them already on the
server under Files-app names, uploads only the missing half. An iPhone and an Android phone import on Windows and
Linux.

### 13.5 D4 — Discover

Search and filters, smart albums (with `smart-albums.json`), places and the map, people, tags, folders and Shared with
you, memories and On this day, the Archive with authentication, Recently deleted, the app lock (Windows Hello and the
Linux PIN), Extract text (server and Windows OCR).

### 13.6 D5 — Edit and tidy

The editor and recipe version 1 (ED-1 to ED-7) with the visual parity tests, metadata editing (ED-8), Duplicates and
Clean up, slideshow polish, set as desktop background, printing.

### 13.7 D6 — Release

- **Packaging:**
  - Windows: a signed MSI (WiX, per-user and per-machine install, upgrades, URL scheme registration, start menu
    entry) and the winget manifest;
  - Linux: the Flatpak manifest for Flathub (KDE runtime ≥ 6.10, the `.metainfo.xml` with screenshots, the minimal
    permissions listed in the manifest with reasons).
- **Product:** all translations wired up, the accessibility pass, the performance pass against §10, the README as a
  product page with screenshots on Windows, KDE and GNOME, and `docs/RELEASE-CHECKLIST.md`.
- **Accept:** a fresh Windows 11 machine installs from the MSI and from winget (a test manifest); a fresh Fedora and a
  fresh Ubuntu install from a local Flatpak repo; both upgrade from the previous build without losing accounts or the
  index.

---

## 14. Roadmap (after v1)

Ordered by the expected value for users. Each item points to the Apple app's design where one exists. **Ahead** means
implemented ahead of the v1 milestones (owner, 2026-12-03: it stays; `STATUS.md` has the evidence); **partly** names
what is built.

| # | Item | Notes | State |
|---|---|---|---|
| R1 | **Edit recipe version 2** | curves and the colour mixer (exact formulas, `EDIT-FORMAT.md` §4.4–4.5), noise reduction, masks where the OS segments images (Windows AI APIs on Copilot+ PCs; none on Linux, where masks are skipped and the photo shows the original), removed objects with the classic fill of §4.9, presets (`edit-presets.json`), copy and paste edits. | Ahead (OS masks: the Windows AI segmentation is a stub, masks change nothing there yet) |
| R2 | **Local photos in the Library** | not-yet-backed-up photos of watched folders shown in the timeline with a badge (Apple §21.1). | Ahead |
| R3 | **Desktop integrations** | default image viewer for local files (with "Upload to Nextcloud"), "Send to Nextcloud Photos" / "Add to album" in Explorer, Dolphin and Nautilus, system notifications (shared albums, On this day, backup done), Windows Search and the KRunner/GNOME Shell search providers. | Ahead, except Windows Search |
| R4 | **More packaging** | Microsoft Store (MSIX), AppImage, Windows ARM64 release, Linux aarch64 Flatpak. | Partly: MSIX (unsigned), portable zip and AppImage (with the self-updater, §2) are built by `release.yml`; Store, ARM64 and aarch64 open |
| R5 | **CI** | GitHub Actions for builds and tests on Windows, Linux and macOS, nightly integration tests. | Ahead (kept, §2); nightly integration tests open |
| R6 | **Photographer tools** | culling with flags and stars (Apple §15), compare view, an external editor round-trip, a RAW workflow. | Ahead |
| R7 | **Memories, richer** | memory films with music, Year in Review (Apple §15). | Ahead (also Through the years and export as video) |
| R8 | **Organising** | the full smart album builder, batch fixes for time, place and name, GPX geotagging, folder rules (Apple §16.4). | Ahead |
| R9 | **Imports** | Google Takeout, iCloud export, OneDrive (Apple §15.7, §7.18.10). | Partly: Google Takeout, iCloud exports and folders; OneDrive open |
| R10 | **HDR display** | gain-map photos and HDR video on HDR screens (Windows advanced colour, Wayland colour management). | Open |
| R11 | **People without Recognize** | only if the OS provides face analysis (a Windows AI API); never an own model. | Open |
| R12 | **Family library / partner sharing** | Apple §7.6 SH-8, §16.7. | Ahead (family library) |
| R13 | **Synced settings, more** | `people.json`, `folder-rules.json` and the rest of `settings.json` (§5.7). | Open (the folder-rules lease is built) |

**Also implemented ahead of the v1 milestones**, from the Apple app's later rounds (Apple §15–§19) and the desktop
features of the 2026-11-27 spec (`archive/`): the Windows screen saver; wallpaper and lock-screen shuffle; photo frame;
photo of the day; add from phone (QR code); stickers; postcards; collages and cards (with printing); then and now; the
travel globe (Qt Quick 3D, flat-map fallback); weekly prompts; colour from the photo and living covers; guest mode; the
command palette and the rule-based natural-language search; similar photos and Insights; motion (Apple §17); the
importance-aware cache (Apple §18); the editable sidebar (Apple §19); notify_push; free up space; the bandwidth limit.
They follow the Apple app's design; their requirement ids are those of the Apple spec.

---

## 15. Prerequisites and open items (need the owner or Nextcloud GmbH)

1. ~~**Repository:** archive or rename the existing `nextcloud/photos-desktop`, then create the fresh repository (§2).~~
   Done differently (2026-12-03): the old attempt is `photos-desktop-old`; `photos-desktop` keeps its history.
2. **Code signing:** a Windows code-signing certificate (Nextcloud GmbH's, an EV or Azure Trusted Signing account)
   for the MSI and the binaries. Until then, builds are unsigned test builds.
3. **winget:** the publisher identity (`Nextcloud.Photos`).
4. **Flathub:** the submission under `com.nextcloud.photos`; Flathub's domain verification for nextcloud.com.
5. **Transifex:** a Transifex resource for the app and the translation bot set up by the Nextcloud team. `.tx/config`
   is in the repo with a placeholder project slug to replace.
6. **Codecs:** confirm how HEVC/HEIC decoding is shipped on Windows (OS decoders vs. bundled libde265/FFmpeg) and in
   the Flatpak (the FFmpeg extension).
7. **Test servers:** a server with Recognize and a TaskProcessing provider (OCR, text2text) for People and AI tests. The
   local test servers have neither.
8. **VMs:** the Windows 11 and Linux VMs on the Mac (§11.2).
9. **Icon artwork:** the app icon in the platform formats (`.ico`, scalable SVG for Linux), from Nextcloud's designers.
