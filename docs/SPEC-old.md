# Nextcloud Photos for Windows and Linux (Qt) — Specification

Version 1.0 · 2026-11-27 · Status: ready for implementation

This document specifies **Nextcloud Photos for desktop**, a C++/Qt reimplementation of the native Apple app
(github.com/nextcloud/photos-apple, "the Apple app") for **Windows and Linux**, built and tested on macOS too. It is
written for the engineer (human or AI-assisted) who builds it and records decisions made with the product owner on
2026-11-27. **Do not re-open the decisions in §2.** If something here turns out to be wrong or impossible, change the
spec in the same PR that changes the behaviour and say why.

**How this spec relates to the Apple spec.** The Apple app is the reference for *behaviour*: what a feature does, its
rules, constants, edge cases and wording. That spec is long (3 800 lines, 12 rounds of decisions) and is copied
unchanged into `reference/apple/SPEC.md` (photos-apple `main` at e246d43, 2026-11-27). This document does not repeat
it. It says **what is different on the desktop**: technology, architecture, platform integration, and how each
Apple feature maps to Windows and Linux (§7, §8). Where this spec says nothing about a feature's behaviour, the Apple
spec applies; references look like "Apple §7.18.4". When the Apple app changes later, its new rounds are taken over
deliberately (a PR that updates §7 here), not automatically.

## 0. Documents in this folder

| File | What it is |
|---|---|
| `SPEC.md` | This document. The source of truth for the desktop app. |
| `reference/apple/SPEC.md` | The Apple app's spec, as of e246d43. The reference for feature behaviour. |
| `reference/apple/EDIT-FORMAT.md` | The edit-recipe format (storage, sync, JSON, exact rendering formulas). The desktop app implements it completely (§7.3). |
| `reference/apple/SERVER-COMPANION.md` | Optional server APIs (S1–S9) the clients use when present. |
| `reference/photos-server-api.md` | Wire formats of the Photos server app on upstream master (WebDAV trees, SEARCH bodies, properties, previews, faces, tags, NC 33–36 matrix). **Read before writing networking code.** |
| `reference/photos-extended-api.md` | APIs of the ~60 unmerged Photos feature branches, and the web app's client algorithms with their constants. |
| `reference/nextcloud-ios-and-nextcloudkit.md` | Login Flow v2, app passwords, previews and auto upload as the Files apps do them (Apple-specific parts don't apply). |

When this spec and a reference disagree, this spec wins for behaviour and the reference wins for wire format; fix
whichever is wrong.

---

## 1. Product

### 1.1 Goal

The Apple app's goal (Apple §1.1) on Windows and Linux: a first-class photo app for photos and videos kept in Nextcloud.
It does what the Photos web app does and everything the Apple Mac app adds — fast browsing of very large libraries,
offline albums, non-destructive editing, memories and films, culling — plus what a desktop is for: backing up folders,
cameras, memory cards and phones, importing whole libraries, and fitting into Explorer, Dolphin and Nautilus.

### 1.2 Target users

- People who replace Google Photos, iCloud Photos or OneDrive Photos with their own or their company's Nextcloud and use
  a Windows or Linux PC.
- Photographers who copy cards to a PC and keep everything on Nextcloud.
- Families who share albums, with a mix of iPhones, Android phones and PCs.
- Users of the Nextcloud desktop sync client who want a real photo app instead of a folder of files.

### 1.3 Non-goals

- General file management and file sync (the Nextcloud desktop client does that).
- A released macOS build: Mac users get the native Apple app. The Mac build exists for development and testing (§2).
- Video editing (as Apple §1.3: only video metadata is editable).
- End-to-end-encrypted folders.
- Apple-only platforms and features without a desktop counterpart: Apple TV, Apple Watch, Vision Pro, SharePlay,
  Continuity Camera, Live Activities, StandBy, Control Center controls (§7.2 lists what replaces the rest).
- White-label builds in v1 (branding kept in one place, §4.9).
- Machine-learning models of our own (§2, §9).

---

## 2. Decisions (final)

| Topic | Decision |
|---|---|
| Identity | Official **Nextcloud Photos** app by Nextcloud GmbH, Nextcloud branding. Repo **github.com/nextcloud/photos-desktop**; the local working folder is `~/Documents/Nextcloud/photos-qt`. |
| Scope | **Full parity with the Apple Mac app** as of e246d43 (all rounds, M0–M12), adapted to the desktop (§7), plus desktop features (§8). Delivered in milestones (§16). |
| Platforms | **Windows and Linux** are the released platforms. **macOS** builds and runs for development and testing only; it is not released and gets no Mac-only integrations beyond what testing needs. |
| Versions | **Qt 6.10 or later, C++23.** Windows 11 (23H2+, x64 and ARM64). Linux: current desktops (e.g. Ubuntu 24.04+, Fedora 41+, Debian 13+; KDE Plasma 6, GNOME 46+; Wayland and X11; x86_64 and aarch64). macOS 15+ for development. |
| UI technology | **Qt Quick / QML** for all UI; C++ for models, sync, storage, media and the performance-critical views (photo grid, viewer canvas, map layer, editor canvas) as custom `QQuickItem`s. |
| Look | **Native per platform**: Windows 11 Fluent on Windows; on Linux **follow the desktop** — Breeze/Kirigami on KDE Plasma, an Adwaita look on GNOME and other GTK-based desktops; the macOS style on the Mac. Shared content views (grid, viewer, map, editor, films) look the same everywhere but take the platform's colours, fonts and metrics. Nextcloud blue (`#0082C9`) is the accent unless the user picks the system accent. |
| Licence | **GPL-2.0-or-later** for all of the app's own code (REUSE, SPDX headers). Code from the Nextcloud desktop client (GPL-2.0-or-later files only) and from the Apple app (MIT, same copyright holder) may be reused or ported. GPL-compatible dependencies (GPL, LGPL, MIT, BSD, Apache-2.0, MPL-2.0) only. Because Qt and libheif are (L)GPL-3, the distributed binaries are effectively under GPL-3. |
| Networking | Own client on **QNetworkAccessManager** (WebDAV, OCS, Login Flow v2, chunked upload v2), with the app's own certificate trust and client certificates. No libcurl, no NextcloudKit equivalents. |
| Server | **Nextcloud 33 and later**, runtime feature detection, optional companion APIs — exactly as Apple §2, §5.2, §5.3. Core features work with the stock Photos app of every supported server. |
| Backup | Optional automatic upload of **watched folders** (chosen by the user), of the **Windows camera-roll folders** (Camera Roll, Screenshots, OneDrive Camera Roll, iCloud Photos), and **import from cameras, memory cards and phones** (mass storage, MTP, PTP). Not the macOS Photos library. Duplicate protection as Apple §7.18.4, adapted in §8.1. |
| Desktop sync client | **Coexist and cooperate**: offer its accounts at login (still a fresh Login Flow and app password), open originals from its synced local copies instead of downloading them, and never upload a photo that lies in one of its sync folders (§5.6). |
| Edits | **Same non-destructive edit recipes as the Apple app, full parity**: read, render, write (`reference/apple/EDIT-FORMAT.md`). An edit made on an iPhone looks the same on Windows and can be changed there, and back. |
| On-device AI | **Only what the operating system provides** (Windows' built-in OCR, face detection and Windows AI APIs; Apple's frameworks on the Mac dev build; nothing on Linux). Never ship, download or run models of our own. Classic, non-learning image processing is fine. Server-side AI (Recognize, Assistant) is used everywhere (§9). |
| Apple-only features | **Desktop equivalents** where they make sense (wallpaper and lock-screen shuffle, a photo-frame screensaver, Windows OCR for Live Text, "Add from phone" by QR code, tray instead of menu bar extra); the rest is dropped with a note (§7.2). |
| Integration | **Tray icon and background operation** (backup, import and sync go on with the window closed; start at login), **file manager and Send to** integration, **default image viewer** for local files, **native notifications and desktop search providers** (§8). |
| Map | **Qt Location with OpenStreetMap raster tiles by default, tile server configurable** (by the user, and by an admin policy), following OSM's tile usage policy (§6.6). |
| App lock | Optional app lock and an always-protected Archive as Apple §8, authenticated by **Windows Hello** on Windows, **Touch ID / password** on the Mac dev build, and an **app PIN** on Linux (and as fallback everywhere). |
| Languages | **All Nextcloud languages through Nextcloud's Transifex from the first release** (Qt `.ts` files, English source). |
| Distribution | Windows: **signed MSI installer + winget**, and **MSIX in the Microsoft Store**. Linux: **Flatpak on Flathub + AppImage**. No Mac distribution. |
| Testing | Local **Windows 11 ARM and Linux desktop VMs on the Mac**, **GitHub Actions** (Windows and Linux runners), and **Linux builds and headless tests on the devel server**. Test servers as the Apple app: the extended test server (devel) and a stock-Photos server. |

---

## 3. Platforms and technology

### 3.1 Toolchain

- **C++23** (MSVC 17.12+ on Windows, GCC 14+ / Clang 18+ on Linux, Apple Clang on the Mac). `-Werror`/`/WX` in CI.
- **CMake 3.30+** with `CMakePresets.json` (presets per OS × debug/release). **vcpkg** in manifest mode for Windows and
  the Mac; on Linux the Flatpak manifest builds the same versions as modules (the KDE runtime provides Qt and KF6).
- **Qt 6.10+** modules: Core, Gui, Quick, QuickControls2, Qml, Network, Concurrent, Multimedia (FFmpeg backend),
  Location, Positioning, Svg, ShaderTools, Quick3D (travel globe only), LinguistTools, Test, QuickTest; `qtimageformats`
  (WebP, TIFF). Qt Quick 3D is GPL-3 in the open-source edition; that is fine for this app (§2).
- **Asynchrony:** Qt's event loop. Sync, outbox, backup and feature detection run on worker threads of their own
  with **blocking** network calls (a local event loop per call, cancellable), which keeps that code as linear as the
  Apple app's async functions; GUI-side loads (previews) use replies and signals. Long CPU work in `QThreadPool`; no
  blocking I/O on the GUI or render thread. *(Changed 2026-11-28 during D0: QCoro was planned but is not needed.)*
- **Format and lint:** `clang-format` (checked-in config), `clang-tidy` (checked-in profile), `qmllint` and
  `qmlformat` for QML; all run in CI.

### 3.2 Libraries

| Purpose | Library | Licence |
|---|---|---|
| Database | **SQLite 3.46+** (amalgamation via vcpkg / Flatpak module, with FTS5, JSON1, R*Tree) through a thin own C++ wrapper | Public domain |
| Secrets | **QtKeychain** (Windows Credential Manager, libsecret / KWallet, macOS Keychain) | BSD-3 |
| HEIC/HEIF/AVIF | **libheif** with libde265 (decode) and dav1d/libaom (AVIF) | LGPL-3 / BSD |
| RAW | **LibRaw** | LGPL-2.1 / CDDL |
| Metadata | **Exiv2** (EXIF, IPTC, XMP read/write; capture time and offset, GPS, orientation) | GPL-2.0+ |
| Colour | **Little CMS 2** (ICC transforms, Display P3 → display) | MIT |
| HDR gain maps | **libultrahdr** (JPEG gain maps); HEIC gain maps through libheif where supported | Apache-2.0 |
| Video, film export | **Qt Multimedia** (FFmpeg backend) — playback, `QMediaRecorder` with `QVideoFrameInput`/`QAudioBufferInput` for film export | LGPL |
| KDE integration | **Kirigami**, **qqc2-desktop-style**, KF6 (only in the KDE look; present in the KDE Flatpak runtime) | LGPL |
| PTP/MTP on Linux | **libgphoto2** (cameras, PTP phones), **libmtp** (MTP phones) | LGPL-2.1 |
| ZIP (Takeout import, export) | **minizip-ng** (ZIP64, read in place) | Zlib |
| UI test driver | **Spix** | MIT |

Anything else needs a reason in the PR and a GPL-compatible licence. No telemetry, crash-reporting or analytics SDKs.

### 3.3 Operating-system APIs

- **Windows:** C++/WinRT for Windows Runtime APIs (toasts, share sheet, Windows Hello, OCR, face detection, lock
  screen, Windows AI APIs from the Windows App SDK), Win32 for shell integration (`IExplorerCommand`,
  `IDesktopWallpaper`, `ReadDirectoryChangesW`, Cloud Files API attributes), WPD (Windows Portable Devices) for
  MTP/PTP, DWM for Mica backdrops.
- **Linux:** D-Bus (QtDBus) for **XDG desktop portals** (OpenURI, Notification, Background, Wallpaper, Email,
  FileChooser, Settings for colour scheme and accent), KRunner (`org.kde.krunner1`), GNOME Shell search provider
  (`org.gnome.Shell.SearchProvider2`), UDisks2 for removable media; inotify for folder watching.
- **macOS (dev only):** Objective-C++ shims only where a test needs them (Keychain via QtKeychain, LocalAuthentication
  for app lock, Vision for parity checks of the OCR feature). Nothing else.

---

## 4. Architecture

The layering is the Apple app's (`reference/apple/SPEC.md` §4, photos-apple `docs/ARCHITECTURE.md`), translated to C++.
The rule is the same: **the database is the only thing the UI reads**; the network writes into it; user writes are
applied to it at once and queued in an outbox.

### 4.1 Repository layout

```
photos-desktop/
  CMakeLists.txt  CMakePresets.json  vcpkg.json
  src/
    model/        # value types: media items, albums, accounts, ids, ServerFeatures. No I/O.
    domain/       # pure algorithms: timeline sections, grid layout, stacks, memories, films plan, clean-up rules,
                  # search parsing, best shot, similarity, cache importance. No Qt GUI, no I/O.
    net/          # HttpClient (QNAM, trust, client certs, retries), DavClient, OcsClient, LoginFlow, FeatureDetector,
                  # Photos APIs, InitialStateScraper, Uploader (PUT, chunked v2), NotifyPush
    store/        # SQLite wrapper, schema + migrations, queries, observed queries, SyncEngine, Outbox
    media/        # ImagePipeline (decode queue, cancel), PreviewCache (memory + disk), decoders (Qt, libheif,
                  # LibRaw), Exiv2 metadata, video streaming device, Live Photos, BlurHash, edit rendering (CPU + GPU)
    backup/       # sources (folders, Windows camera roll, devices), ledger, matcher, BackupEngine, device import
    core/         # composition root: AppModel (accounts, keychain, notifications), SessionModel (services of the
                  # shown account), BackupModel, offline files, transfers, settings, policies
    platform/     # interfaces + per-OS backends: windows/, linux/, macos/ (tray, autostart, notifications,
                  # share, wallpaper, OCR/AI, auth, search providers, devices, file-manager hooks)
    ui/           # QML module Nextcloud.Photos: screens, components, per-platform chrome (§6.2),
                  # C++ QQuickItems: PhotoGrid, ViewerCanvas, MapLayer, EditorCanvas, FilmPlayer
    app/          # main(), single-instance handling, command line, Windows .scr entry
  shell/          # Windows Explorer command (DLL), Linux service menus / Nautilus extension, .desktop, metainfo
  packaging/      # windows/ (WiX MSI, MSIX manifest, winget), linux/ (Flatpak manifest, AppImage recipe)
  tests/          # Qt Test per library, QML tests, fixtures (recorded server responses, parity cases, golden renders)
  tools/          # test server scripts, golden-render export, translation helpers
  docs/  LICENSE  LICENSES/  REUSE.toml  .clang-format  .clang-tidy  .tx/  .github/
```

Libraries depend downwards only, in the order of the list (`model` ← `domain` ← `net` ← `store` ← `media` ←
`backup` ← `core` ← `platform` ← `ui` ← `app`). `domain` depends only on `model` and Qt Core and is fully testable
without a server, a GPU or a window.

### 4.2 Identifiers

| Item | Value |
|---|---|
| Linux app id (Flatpak, D-Bus, `.desktop`, metainfo) | `com.nextcloud.photos` |
| Windows MSIX identity / AUMID | `Nextcloud.Photos` (publisher Nextcloud GmbH; final values from the Store reservation, §17) |
| Windows MSI product | "Nextcloud Photos", per-user and per-machine install, upgrade code fixed in `packaging/windows` |
| macOS dev bundle id | `com.nextcloud.photos.desktop` (so it can sit next to the native Apple app; never released) |
| Executable | `nextcloud-photos` (`nextcloud-photos.exe`), screensaver `NextcloudPhotos.scr` |
| Data and cache folders | `nextcloud-photos` in the platform's app-data and cache locations (`nextcloud-photos-qt` for the Mac dev build) — never the desktop client's `Nextcloud` folder |
| URL scheme | `nextcloudphotos://` — the same routes as the Apple app (Apple §4.8), so links and QR codes work across apps |
| Not registered | `nc://` — it belongs to the Nextcloud desktop client (it opens files in local editors). Login links `nc://login/…` are accepted by paste only. |

### 4.3 Layers

1. **Networking** (`net`): `ServerConnection` per account (HttpClient, user agent, credentials, trust). DAV requests
   parsed with an own `QXmlStreamReader` multistatus parser that keeps **all** properties; XML bodies built by tested
   builder functions that escape every value. OCS always with `OCS-APIRequest: true`. 401 handling as Apple §5.1.6.
2. **Store** (`store`): one SQLite database per account plus a global one, WAL mode, schema as Apple §5.4.2 (same
   tables and columns, so fixtures and reasoning carry over), plus the desktop tables of §8.1.3. One writer thread per
   database; readers use their own connections.
3. **Observed queries**: a query object re-runs (debounced, off the GUI thread) when a transaction commits that touched
   one of its tables (`sqlite3_update_hook` + commit hook on the writer, table sets per query), and delivers the new
   rows to a `QAbstractItemModel` with minimal change sets. This replaces GRDB's `ValueObservation`.
4. **Sync engine**: one per account, on its own thread; initial sync, incremental sync, reconciliation and conflict
   rules exactly as Apple §5.4.3–§5.4.5.
5. **Outbox**: as Apple §4.3.4 and §5.4.5 (optimistic writes, per-file ordering, up to 5 in parallel, backoff, 412/404
   by file id, 423 handling, "Couldn't sync" banner with retry/discard).
6. **Media pipeline** (`media`): §4.6.
7. **Feature model**: `ServerFeatures` per account, consulted by screens and services; unavailable features are
   hidden, or explained where users would look for them (Apple §4.3.6).
8. **Platform layer** (`platform`): every OS-specific capability behind an interface with a "not available"
   implementation, chosen at runtime (Windows vs Linux desktop vs macOS; Flatpak vs not; package identity or not). The
   rest of the code never includes OS headers.

### 4.4 Processes, threads and background operation

- **One process.** Closing the last window keeps the app running in the tray while backup, device import, offline
  sync or a film export has work, or when "Keep running in the background" is on (default on once backup is turned on;
  §8.3). Quit from the tray or the app menu ends it.
- **Single instance** per user: a second launch (file open from Explorer, a deep link, a "Send to", the command line)
  hands its arguments to the running instance over `QLocalServer` and exits.
- Threads: GUI thread, Qt Quick render thread, one writer per database, a sync thread per account, a decode pool
  (cores − 1), a hashing/backup thread, a network thread pool inside QNAM. Shared state crosses threads only as
  immutable values or through the store.
- The Windows Explorer command DLL and the `.scr` screensaver are thin: they start or message the main process, or (the
  screensaver) read the offline/preview cache read-only. They never write account data.

### 4.5 Logging and diagnostics

Qt logging categories per library (`ncp.net`, `ncp.sync`, …). A rotating log file in the app data folder, redacted
when written, kept by default, exportable via "Export diagnostics…" — exactly Apple §4.5. Never passwords, tokens,
full URLs with tokens, account names or file names.

### 4.6 Media pipeline

- **Previews** as Apple §5.5.1: the Photos preview route, buckets 64/256/1024/4096 chosen from the tile's device
  pixels, blurhash while loading, local thumbnail from the original when the server has no preview.
- **Decoding** on the decode pool: Qt image readers (JPEG, PNG, WebP, GIF, TIFF), libheif (HEIC/HEIF/AVIF), LibRaw
  (RAW/DNG; embedded preview first, full demosaic in the viewer and editor). Colour-managed with Little CMS to the
  monitor's profile; HDR originals (gain maps) shown with high dynamic range where the platform supports HDR output
  (Windows HDR via Qt's scRGB swap chain; Linux where the compositor supports it, else tone-mapped).
- **Textures**: decoded tiles go to the scene graph as textures created on the render thread; a texture budget per
  window (§12) with the importance-aware eviction of Apple §18.2.
- **Disk cache** keyed by account, file id, ETag and bucket (Apple §18.1 "one cache key per photo"), LRU with the
  per-size pools of Apple §18.2.3; previews are stored as **WebP** (the role HEIC plays in Apple §18.3.3: smaller files,
  fast decode on every platform). Default limit 4 GB (setting 500 MB – 100 GB; desktops have room).
- **Video**: `QMediaPlayer`. Local copies first (offline file, cached original, the desktop client's synced copy,
  §5.6); otherwise streamed through an own `QIODevice` that fetches byte ranges with the app's HttpClient (so trusted
  certificates and client certificates apply — the role of Apple's resource-loader delegate). Renditions for formats
  the platform's FFmpeg can't decode as Apple §5.5.3.
- **Live Photos**: as Apple §5.5.4; play on hover over the "Live" badge, on a "Live" button and with a key.

### 4.7 Settings storage

User settings in the global database (not `QSettings`, so the store's change observation works for them too);
per-device UI state (window geometry, sidebar layout, last tab) in `QSettings`. The server's Photos user config is
mirrored and written back as Apple §4.7 / §7.25.

### 4.8 Deep links and command line

- `nextcloudphotos://` routes and web-URL handling exactly as Apple §4.8 (account as `user@host`, ask before
  switching accounts, public album links open the "Open public link" dialog first).
- Command line (also what file-manager hooks and automation use): `nextcloud-photos [FILES…]` opens local files in the
  viewer (§8.5); `--upload FILES… [--album NAME] [--folder PATH]`, `--open URL`, `--backup-now`, `--pause-backup`,
  `--import-device`, `--minimized`, `--quit`. All go through the single running instance. This, D-Bus and the URL
  scheme replace App Intents/Shortcuts (Apple §7.23).

### 4.9 Branding

One `Brand` type (name, accent, logos, privacy/help/source URLs, default upload folder, update channel, map tile
defaults, policy overrides) as Apple §4.9.

---

## 5. Server integration

Apple §5 applies unchanged unless this section says otherwise: versions (§5.2), feature detection with the initial-state
scraper and probes (§5.3), the local index and sync (§5.4), previews, originals and video (§5.5).

### 5.1 Login and accounts

1. URL normalisation, `status.php`, version check (≥ 33), **Login Flow v2** as Apple §5.1.1, with the login URL opened
   in the **default browser** (`QDesktopServices::openUrl`, on Flatpak through the OpenURI portal) and the poll
   endpoint polled every second. No embedded web view. A "Copy login link" button helps when the browser runs on
   another profile or machine.
2. **Accounts of the desktop client** (§5.6) and **pasted login links** (`nc://login/server:…&user:…&password:…`,
   `nc://onetime-login/…`, also dropped as text) prefill the login, show server and user first, and still run a fresh
   Login Flow v2 — every app keeps its own app password.
3. App password in the **OS keychain** via QtKeychain (one item per account, service `Nextcloud Photos`). On Linux
   without a Secret Service (rare minimal desktops) the app explains and refuses to store the password in clear text.
4. **Certificates**: system trust by default; on an untrusted certificate show its details and let the user trust this
   host's leaf certificate (stored per host in the app data folder); a changed certificate is handled as Apple §8.
   **Client certificates** (PKCS#12 import, key in the keychain) for mTLS. Login in the browser then needs the same
   certificate in the browser; the dialog says so.
5. **Multiple accounts**, one shown per window (different windows may show different accounts), backup bound to one
   account — Apple §5.1.5.
6. **401, remote wipe, logout** (revoke app password, delete keychain items, account database, caches, offline files)
   — Apple §5.1.6–§5.1.7.
7. **User agent:** `Mozilla/5.0 (Windows) Nextcloud-Photos-Desktop/<version>` (`Linux`, `macOS`). Before release,
   check the server's client regexes (`lib/public/IRequest.php`): it must not match the desktop sync client
   (`mirall`), the Apple app or the mobile apps, and should give a sensible name in Settings › Security › Devices.
8. **Policies** (the role of MDM/AppConfig, Apple §5.1.9) with the same keys — `serverUrl`, `username`,
   `disable_multiaccount`, `enforce_passcode_lock`, `disable_log`, `disable_backup` — plus `map_tile_url`: on Windows
   from `HKLM\Software\Policies\Nextcloud GmbH\Nextcloud Photos` (deployable by GPO/Intune, like the desktop client's
   policies), on Linux from `/etc/nextcloud-photos/policy.json` (outside Flatpak; inside Flatpak only if readable,
   §17).

### 5.2 Feature detection

As Apple §5.3. Desktop addition: the `notify_push` capability (§5.5).

### 5.3 Index and sync

As Apple §5.4, with the same budgets. Triggers: start, window shown after ≥ 5 min in the tray, every 5 min while a
window is visible, every 30 min in the tray, after own uploads, on a `notify_push` event, on "Sync now"
(Ctrl+Shift+R / ⇧⌘R), and when the network comes back (`QNetworkInformation`).

### 5.4 Previews, originals, video

As Apple §5.5, with §4.6. Originals first come from the desktop client's synced copy when it is current (§5.6).

### 5.5 Notifications without a push proxy

Desktops have no APNs. The app gets notifications like the desktop client does:

- With the **notify_push** app on the server (capability `notify_push`): one WebSocket per account (authenticated with
  the app password), listening for `notify_file` (→ incremental sync) and `notify_notification` (→ fetch notifications).
- Otherwise **poll** `GET /ocs/v2.php/apps/notifications/api/v2/notifications` with `If-None-Match` every 5 minutes
  while running (also in the tray).
- Only notifications with `app == "photos"` are shown (On this day; companion notifications for album shares, new
  photos in shared albums and comments, Apple §7.21). Everything else is the desktop client's business. Shown as native
  notifications (§8.6); clicking opens the matching view.

### 5.6 The Nextcloud desktop sync client

The desktop client (`nextcloud/desktop`) is read **read-only and defensively**; every read can fail and just means
"no desktop client data".

- **Where:** its configuration `nextcloud.cfg` (Windows `%APPDATA%\Nextcloud\`, Linux `~/.config/Nextcloud/`, inside
  Flatpak only with read access to that folder, §17; macOS `~/Library/Preferences/Nextcloud/`), INI format: accounts
  (server URL, user id, display name) and per-account sync folders (local path, remote target path, virtual-files
  mode). Each sync folder has its journal `.sync_*.db` (SQLite; opened with `SQLITE_OPEN_READONLY`, no locks taken
  beyond SQLite's own, never written) mapping paths to file ids, ETags and sync state.
- **Accounts:** offered on the login screen as "Use an account from Nextcloud desktop client" (prefill server and user).
- **Local copies:** for a file whose server path lies in a sync folder, the app looks up the journal by file id; if
  the local file exists, is **hydrated** (not a virtual-file placeholder: on Windows the Cloud Files placeholder
  attributes, on Linux/macOS the `.nextcloud` suffix files) and its journal ETag equals the index's ETag, the viewer,
  editor, video player, export and offline features read it instead of downloading. A placeholder is never opened
  (that would make the client download it behind the user's back) unless the user chose "Use online-only files from
  the desktop client" (off).
- **Uploads:** a backup source or a manual upload of a file **inside a sync folder** is not uploaded by this app — the
  desktop client uploads it. Backup shows such files as "Synced by the Nextcloud desktop client", and adding a sync
  folder as a watched folder is refused with that explanation.
- **Writes** the app does on the server (favourite, metadata, rotations "overwrite original", deletes, moves) reach the
  synced copy through the desktop client as usual. The app never writes into a sync folder itself.

---

## 6. User experience

### 6.1 Principles

Apple §6.1, read for each desktop: native to the platform it runs on, fast (everything from the local store), honest
about sync and backup state, true to the server's model. Mouse, keyboard and touch (Windows tablets, Linux
convertibles) all work; every action is reachable by keyboard.

### 6.2 Platform looks

One QML code base. Screens and their logic are shared; the **chrome** (window frame, navigation pane, toolbars, menus,
dialogs, controls) follows the platform: the Qt Quick Controls style is chosen at startup, and the components switch
on `Theme.desktop` (*changed 2026-11-28: conditional components instead of QML file selectors; same effect, fewer
files*):

| Selector | When | Controls | Chrome |
|---|---|---|---|
| `+windows` | Windows 11 | Qt Quick Controls **FluentWinUI3** style | Mica backdrop; title bar merged with a command bar; navigation pane on the left (NavigationView pattern); "More" (…) menus; no menu bar (as Windows Photos); dialogs as content dialogs; Segoe UI Variable, Segoe Fluent Icons (system font). |
| `+kde` | KDE Plasma (`XDG_CURRENT_DESKTOP`) | **org.kde.desktop** (qqc2-desktop-style) + **Kirigami** | Server-side decorations; menu bar (can be hidden, Ctrl+M) and main toolbar as in Gwenview/Dolphin; Kirigami sidebar; Breeze icons from the icon theme; colours from the Plasma colour scheme. |
| `+gnome` | GNOME and other GTK desktops (Cinnamon, Xfce, Budgie, …) | **Own "Adwaita" style** for Qt Quick Controls (libadwaita metrics, colours and states; light/dark/high contrast; accent from the portal on GNOME 47+) | Client-side decorations with a **header bar**; split view with a sidebar; primary menu (☰) instead of a menu bar; Adwaita symbolic icons from the icon theme, bundled fallbacks. |
| `+macos` | macOS (dev) | Qt's **macOS** style | Native menu bar (`MenuBar` with native menus), unified toolbar, SF-like metrics. No polish beyond what testing needs. |

- **Icons:** one semantic icon map (`ui/icons.json`: `favorite`, `share`, `album-add`, …) to per-platform names; a
  bundled fallback set (Fluent UI System Icons, MIT) when the theme lacks one.
- **Dark mode, contrast, accent, fonts, scaling** follow the system (`QStyleHints::colorScheme`, the Settings portal,
  Windows UI settings); per-monitor DPI and fractional scaling.
- **Materials:** what the Apple app does with Liquid Glass (Apple §17) is done with each platform's own materials —
  Mica/Acrylic on Windows, Plasma's blur where available, solid Adwaita surfaces on GNOME. Transitions, zoom
  animations and motion of Apple §17 are kept in the shared content views, and follow "Reduce motion"
  (Windows animation setting, GNOME `enable-animations`, Plasma's animation speed).

### 6.3 Information architecture

The Apple Mac app's (Apple §6.2 and §19, the slim sidebar):

- **Navigation pane / sidebar**: Library, Favorites, Memories, People, Places; group Albums (pinned and recent albums,
  All Albums, Shared); group Utilities (collapsed): Folders, Tags, Archive, Recently deleted, Clean up, Insights,
  Stickers, **Backup**, **Import**; the account row at the bottom (accounts, Add account…, Settings). Editable as Apple
  §19.1 (pin, hide, reorder, restore defaults).
- **Toolbars** as Apple §19.2: one filter menu, one zoom control, Upload when needed, a calm viewer.
- **Search** in the toolbar (Ctrl+F / ⌘F) and the **command palette** (Ctrl+K / ⌘K, Apple §16.2).
- **Windows**: albums, people and places open in new windows (Ctrl+Shift+N / middle-click / context menu), restored at
  start. Settings is a window (Windows, macOS) or a preferences dialog (KDE, GNOME), with the pages of Apple §20.4.2.

### 6.4 Commands and shortcuts

Every command of the Apple Mac app's menus (Apple §6.2 "macOS specifics", §19) exists on every platform: in the menu
bar (KDE, macOS), the command bar's and "More" menus (Windows), the primary and context menus (GNOME), and always in
the command palette. Keys use each platform's conventions (`QKeySequence::StandardKey` where one exists; Ctrl on
Windows/Linux where the Mac uses ⌘; Delete moves to Recently deleted, Shift+Delete deletes permanently after
confirmation; F11 full screen; F2 rename; Alt+Enter info on Windows, Ctrl+I elsewhere; Space quick look; arrow keys,
Home/End, Page Up/Down in the grid; 1–5 / P / X for culling, Apple §15.2). A shortcuts overview (Ctrl+? /
Ctrl+F1 on KDE) lists them all.

### 6.5 Photo grid

Apple §6.4 and §17.2: square or aspect tiles, zoom levels that morph (Ctrl+wheel, pinch on touchpads, Ctrl+plus/minus),
sticky month and day headers, the date scrubber, badges, rubber-band selection, Ctrl/Shift-click, range select by
keyboard, select-all per section. Implemented as one C++ `QQuickItem` (`PhotoGrid`) that lays out sections from the
domain layout code and draws tiles as scene-graph nodes from the texture cache — not a `GridView` with a delegate
per tile — so that 100 000+ items scroll at the display's refresh rate (§12). Accessibility goes through
`QAccessibleInterface` objects per visible tile.

### 6.6 Map

Places and the map (Apple §7.8, §19.1) with **Qt Location** and a raster tile provider: default
`https://tile.openstreetmap.org/{z}/{x}/{y}.png` with the attribution shown, a valid identifying User-Agent, tiles
cached on disk for 30 days, no bulk prefetching (OSM tile usage policy). The tile URL template is a setting
(Settings › Map) and a policy (`map_tile_url`, §5.1.8). Clustering of up to 50 000 photos is done in C++ (`domain`)
and drawn by an own map layer item. If the configured server refuses tiles, the map says so and the Places grid still
works.

### 6.7 Empty, loading and error states

Apple §6.3.

---

## 7. Features

### 7.1 Parity map

Every Apple feature is in scope (§2 "Scope"). The table says how each part of the Apple spec carries over. "Same" means:
implement Apple's behaviour, rules and wording as written; platform words change ("Finder" → "Explorer"/"file
manager", "⌘" → the platform's key).

| Apple spec | Desktop | Notes |
|---|---|---|
| §7.1 Timeline, stacks | Same | RAW+JPEG and burst rules as written; bursts recognised from file names and the alike-frames rule (no PhotoKit `burstIdentifier`). |
| §7.2 Viewer | Same | Full screen F11; filmstrip; Live Text → §9. |
| §7.3–7.4 Selection actions, info panel | Same | Info as a side panel (all platforms). |
| §7.5 Albums, §7.6 Sharing | Same | Sharing UI as dialogs; share to other apps via the Windows share sheet, the Email portal on Linux, "Copy link" everywhere (§8.6). |
| §7.7 Search, filters, smart albums | Same | Natural-language parsing → §9. |
| §7.8 Places and map | Same | Qt Location, §6.6. |
| §7.9 People, §7.10 Tags, §7.11 Folders and Shared with you | Same | |
| §7.12 Memories, On this day | Same | |
| §7.13 Archive and hidden | Same | Protected by app-lock authentication, §10. |
| §7.14 Recently deleted, §7.15 Duplicates, Free up space | Same | "Free up device space" applies to backup sources the user allows to be cleaned (§8.1.6). |
| §7.16 Editing; §16.3 non-destructive edits, RAW, Live effects, undo history; §21.5 remove objects; §21.6 editing depth | **Same, full recipe parity** | §7.3. |
| §7.17 Manual upload | Same | Upload dialog, drag & drop from the file manager, Send to, command line. |
| §7.18 Backup (PhotoKit) | **Adapted** | §8.1 (folders, devices). |
| §7.19 Offline; §15.8.1 smart offline | Same | Offline files in the app data folder; "Use the desktop client's copy" when present (§5.6). |
| §7.20 Smart features | Adapted | §9. |
| §7.21 Notifications | Adapted | §5.5, §8.6. |
| §7.22 Widgets | Adapted | Tray (§8.3); Windows Widgets Board and a Plasma widget are later options (§16, D9). |
| §7.23 App Intents, Siri, Shortcuts, Spotlight | Adapted | Command line, URL scheme, D-Bus actions; search providers (§8.6). |
| §7.24 Share extension, drag & drop, export | Adapted | Send to / file-manager menus (§8.4), drag & drop (§8.7), Export… to a folder with metadata. No device photo library. |
| §7.25 Settings | Same | Plus desktop pages: Background & startup, File manager, Default viewer, Map, Desktop client. |
| §8 Security and privacy | Adapted | §10. |
| §9 Accessibility and localisation | Adapted | §11. |
| §15.1 Memory films, Year in Review | Same | Rendering with Qt Quick; export to MP4 (H.264/AAC) with `QMediaRecorder`; §17 codec item. |
| §15.2 Photographer's Mac: culling, compare, external editors, card import | Same | Card/camera import merges with §8.2. External editors: GIMP, darktable, RawTherapee, Krita, Photoshop, Affinity, the system's default — "Edit in…" downloads, opens, and uploads the saved result as a new version or copy, as Apple §15.2. |
| §15.3 Apple TV and Watch | Dropped | Not applicable. |
| §15.4 Ambient | **Desktop equivalents** | Wallpaper and lock-screen shuffle, photo-frame mode and screensaver (§8.8). StandBy, Live Activity, Controls, Vision Pro memory room dropped. |
| §15.5 Feel and craft | Same, minus haptics | "Similar photos": classic perceptual hashes and colour statistics (§9), not Vision feature prints; results may differ from the Apple app's, the rules (thresholds, grouping) are the same. |
| §15.6 Then and now, travel globe | Same | Globe with Qt Quick 3D. |
| §15.7 Imports (Google Takeout, iCloud, others) | Same | A natural desktop task; ZIPs read in place with minizip-ng. |
| §15.8.2 Stickers | Adapted | "Make Sticker" needs subject segmentation: Windows AI image object extractor where available (§9), otherwise hidden; the sticker book and existing stickers work everywhere. |
| §15.8.3 Collage and card, §15.8.4 Photo of the day | Same | Photo of the day can also become the wallpaper (§8.8). |
| §16.1 Library: moments, scrub to peek, range select, story cards | Same | |
| §16.2 Command palette, natural-language search, photo descriptions | Adapted | Rule-based query parsing everywhere; on-device descriptions only via OS AI (§9); server captions everywhere. |
| §16.4 Organising: smart album builder, batch fixes, GPX geotagging, folder rules | Same | Shortcuts actions → command line and D-Bus (§4.8). |
| §16.5 Stats, loupe and filmstrip culling | Same | Continuity Camera → "Add from phone" (§8.9); Mac menu bar extra → tray (§8.3). |
| §16.6 Through the years, film styles | Same | SharePlay dropped. |
| §16.7 Postcards, family library, weekly prompts | Same | Lock Screen shuffle album → §8.8. |
| §16.8 Colour from the photo, living album covers, guest mode | Same | Guest mode hides the other windows and the tray menu's account items. |
| §17 Motion and glass | Adapted | Motion kept; materials per platform (§6.2). |
| §18 Caching for the photos that matter | Same | WebP instead of HEIC storage; desktop memory budgets (§12). |
| §19 Sidebar and toolbars | Same | Per-platform chrome (§6.2). |
| §20 Stabilisation | Process | Its lessons apply: zero warnings, UI smoke tests in CI, stock-server checks, accessibility and German (and all Transifex languages) reviewed. |
| §21.1 Backup you can see | Adapted | Local photos from backup sources that are not on the server yet appear in the Library with a badge (§8.1.5). |
| §21.3 Search by meaning | Not built | Same reason: it needs a model of our own. |
| §21.4 Best shot | Adapted | Classic sharpness, exposure, eyes-open via OS face detection where available (§9). |
| Appendix A web parity matrix | Same | All rows. |

### 7.2 Apple-only features: what replaces them

| Apple | Desktop |
|---|---|
| PhotoKit camera-roll backup, background-upload extension | Watched folders, Windows camera-roll folders, device import; the app's own background operation in the tray (§8.1–§8.3) |
| Share extension | "Send to Nextcloud Photos", file-manager menu entries, Windows share target (MSIX) (§8.4) |
| Widgets | Tray icon and menu; later a Windows Widgets Board widget and a Plasma widget (D9) |
| Siri, App Intents, Shortcuts | Command line, URL scheme, D-Bus `com.nextcloud.photos` actions |
| Spotlight | KRunner and GNOME Shell search providers; Windows Search via MSIX app-content indexing and jump lists (§8.6) |
| Push notifications | notify_push or polling, native notifications (§5.5, §8.6) |
| Face ID / Touch ID / Optic ID | Windows Hello; app PIN on Linux (§10) |
| Live Text, Visual Look Up | Windows OCR / Windows AI text recognition; Visual Look Up dropped (§9) |
| Lock Screen album, wallpaper | Desktop wallpaper and lock-screen shuffle (§8.8) |
| StandBy, Apple TV slideshows | Photo-frame mode and the Windows screensaver (§8.8) |
| Continuity Camera | "Add from phone" by QR code (§8.9) |
| Mac menu bar extra | Tray (§8.3) |
| Export to the device's Photos library | Export… to a folder (originals with metadata, or edited JPEG/HEIC/AVIF) |
| Apple TV, Watch, Vision Pro, SharePlay, Live Activities, Controls, haptics | Dropped |

### 7.3 Editing parity

- The edit recipe format, storage (`/.nextcloud-photos/edits/<fileId>.json`), conditional writes, conflict rule and the
  original-version handling are implemented **exactly** as `reference/apple/EDIT-FORMAT.md` (v1 and v2, unknown keys
  preserved when a recipe is rewritten).
- **Rendering formulas** (EDIT-FORMAT §4) are implemented twice from one description: a **CPU reference renderer**
  (float32, used for export, "Apply edits to the file", thumbnails and tests) and a **GPU renderer** (QRhi shaders,
  used for the live editor and the viewer). Both are tested against **golden renders** made by the Apple app's renderer
  for a fixed set of photos × recipes (mean ΔE2000 ≤ 1.0, max ≤ 3.0 per image; `tools/golden-renders/` documents how
  to regenerate them on the Mac).
- **Masks** (subject, background, sky, people) are found on the device when rendering (EDIT-FORMAT §4.6). Where the OS
  offers segmentation (Windows AI APIs, §9), masks apply; where it doesn't, a mask "changes nothing", as the format
  specifies. The editor says why a mask has no effect on this PC and keeps the mask in the recipe.
- **Remove objects** (Apple §21.5) uses the specified classic fill; the brush and stored bitmap mask work everywhere;
  "people in the background" picking needs OS person segmentation, else hidden.
- RAW develop with LibRaw; RAW parameters of the recipe mapped as EDIT-FORMAT specifies.

---

## 8. Desktop features

### 8.1 Backup

#### 8.1.1 Sources

A backup has one account, a destination (as Apple §7.18.2: `photosLocation` or a chosen folder the timeline shows,
subfolders year/month by default, original names, originals) and **sources**:

- **Watched folders**: any local folder chosen by the user, with subfolders. Exclusions: folders inside a desktop-client
  sync folder (§5.6), hidden folders, the app's own data, temporary and partial files (`*.part`, `*.tmp`,
  `~$*`, `.~lock*`, Adobe `.lrdata`, …). Only files with a timeline MIME type (Apple §5.3 lists + RAW), and sidecars that
  belong to a photo (`.xmp`, `.aae` are uploaded next to it when "Upload sidecar files" is on, default off).
- **Suggested folders** offered in setup when they exist: Windows `Pictures\Camera Roll`, `Pictures\Screenshots`
  (off by default), `OneDrive\Pictures\Camera Roll` ("OneDrive Camera Roll"), `Pictures\iCloud Photos` (iCloud for
  Windows); Linux `~/Pictures` (XDG pictures dir). **Online-only files** (OneDrive or iCloud placeholders, Cloud Files
  API attributes) are only backed up when the user turns on "Download online-only files to back them up" for that
  source (off by default); otherwise they are listed as "Online only".
- **Devices** (§8.2): imports from cameras, memory cards and phones also go through the backup engine, the ledger and
  the matcher.

Folder watching uses `ReadDirectoryChangesW` on Windows and inotify on Linux (with a full rescan when the watch limit is
reached or events are lost), plus a daily rescan. A file is taken only after it has not changed for 10 s.

#### 8.1.2 Options

Apple §7.18.2 where it applies (destination, subfolders, names "Original" or "Like Nextcloud Files", photos/videos,
"from date"). Formats: originals only (no conversion on the desktop). Network: pause on **metered connections**
(`QNetworkInformation::isMetered`, default on); power: pause on battery (default off), pause while a full-screen app
or a game runs (Windows "Focus" / busy state, default on); bandwidth limit (default none). Deleting a local file never
deletes it on the server.

#### 8.1.3 Ledger

`backupFile(sourceId, relativePath, size, mtime, sha256, captureTime, state, serverPath, serverFileId, serverEtag,
matchedBy, attempts, lastError, checkedAt)`, states and `matchedBy` values as Apple §7.18.3 (`filesLedger` becomes
`desktopClient`). Sources have stable ids (a folder: its path and volume serial; a device: its serial, §8.2). The
**SHA-256 of every file is computed locally** (cheap on a desktop); a file that was renamed or moved within the sources
is recognised by its hash and not uploaded again. Passes are incremental (change events, then mtime/size compare), the
whole source set daily.

#### 8.1.4 Duplicate protection

An upload happens only if **none** of these finds the file:

1. **Own ledger** — by source + path + size + mtime, then by SHA-256.
2. **Desktop sync client** — the file lies in a sync folder (§5.6): not ours to upload.
3. **Server hash** — companion §S3 where available; the app always sends `OC-Checksum: SHA256:<hex>`.
4. **Server reconciliation by time** — Apple §7.18.4 layer 4 unchanged (capture second from EXIF via Exiv2, size, name
   number, pixel size, shifted EXIF time). This finds what the Apple app, the Files and Android apps' auto upload or a
   web upload already put on the server.
5. **Destination check** before each PUT — Apple §7.18.4 layer 5.

The first run shows "Already on your server: N · Will upload: M · Details", as Apple §7.18.4. Tests as Apple §11.1
"Backup dedup tests", plus files uploaded earlier by the Android app and by the Apple app with "Most compatible".

#### 8.1.5 Backup you can see

As Apple §21.1, for local files: photos in the backup sources that are not on the server yet appear in the Library at
their capture time with a "Not backed up" badge, from local thumbnails; "Back up now" on a selection; a backup summary
in the Library and the account row; the Backup screen lists what is waiting, failed, online-only or synced by the
desktop client. Large files (≥ 2 GB) upload with chunking v2 and resume after restarts (Apple §21.1.3).

#### 8.1.6 Free up space

"Remove backed-up photos from this PC" (Apple §7.18.8) for watched folders the user marked as "may be cleaned up" and
for devices (§8.2): only verified uploads (server lists the file with the same size and, when known, file id; never
name-only matches), local files moved to the **recycle bin / trash**, never deleted outright; never for files newer
than 30 days unless the user chooses.

### 8.2 Import from cameras, memory cards and phones

- **Detection**: removable volumes with a `DCIM` folder (Windows device notifications; Linux UDisks2), **MTP/PTP
  devices** (Windows Portable Devices; Linux libgphoto2/libmtp — Android phones, iPhones over PTP, cameras over USB).
  The iPhone's own "Transfer to Mac or PC: Automatic/Keep Originals" setting decides whether HEIC or JPEG arrives;
  the import says which.
- **Import window** (also File › Import from Device…, and a notification when a device is plugged in, "Ask / Always
  import / Ignore this device"): the device's photos and videos as a grid, grouped by day, with "New", "Already on
  your Nextcloud" (matcher, §8.1.4) and "Imported before" marks; select all new; destination folder and optional
  album; culling keys (Apple §15.2) work here; "Delete from device after verified upload" (Apple §15.2 rules; only
  where the device allows deleting).
- **Automatic import** per device (remembered by serial): new items upload in the background, the device may be
  unplugged and plugged in again — the import resumes from the ledger.
- Copies are read directly from the device and uploaded; a local staging copy is made only when the device protocol
  requires it (MTP partial reads), in the cache folder, removed after upload.

### 8.3 Tray and background operation

- Tray icon (`QSystemTrayIcon`; StatusNotifierItem on KDE; on GNOME only with the AppIndicator extension — without it
  the app keeps running and is reachable from the launcher, and the Background portal lists it): state (up to date,
  uploading n of m, paused, error), progress ring on Windows, menu with Open, Back up now, Pause for 1 h / until
  tomorrow / Resume, current device import, account, Quit.
- **Start at login** (setting; default on once backup or automatic import is turned on): Windows Run key (MSI) or
  `StartupTask` (MSIX); Linux XDG autostart, through the **Background portal** inside Flatpak. Starts minimised to the
  tray.
- Sleep and shutdown: uploads stop cleanly and resume (chunked uploads keep their upload folder).

### 8.4 File manager integration and "Send to"

- **Windows**: an Explorer context-menu command "Nextcloud Photos ›" with *Upload*, *Upload to album…*, *Back up this
  folder* — through an `IExplorerCommand` handler (Windows 11 first-level menu needs package identity: shipped in the
  MSIX, and with a sparse package in the MSI); a **Send to** shortcut ("Nextcloud Photos"); a **share target** in the
  Windows share sheet (MSIX / sparse package).
- **KDE Dolphin**: a service menu (`kio/servicemenus/com.nextcloud.photos.desktop`) with the same actions.
- **GNOME Files (Nautilus)**: a Nautilus extension (Python, `nautilus-python`) or, where that is not available, a
  Nautilus script; installed from Settings › File manager when the package cannot install it (Flatpak, AppImage).
- **Everywhere**: the `.desktop` file declares the image and video MIME types, so "Open with Nextcloud Photos" works in
  every file manager; an action "Upload to Nextcloud Photos".
- All of them call the running instance (§4.4) with the selected files; uploads show the Upload dialog (account,
  folder, album) unless "Upload without asking" is on.

### 8.5 Default image viewer

The app can be chosen as the system's viewer for images and videos (Windows Default apps — registered capabilities and
file associations; Linux MIME associations). Opening a **local file** shows the **local viewer**: the file and its
neighbours in the folder (arrow keys), zoom, Live Photo pairs, video, info with EXIF, rotate (lossless for JPEG where
possible, writing the file after asking), Delete (to the recycle bin/trash), and the photo-specific extras:
**"On your Nextcloud ✓"** (matcher, §8.1.4) or **Upload** / **Add to album…**, and "Show in Library" when it is there.
Opening is fast (no account needed, no sync started first; target < 300 ms for a 24 MP JPEG on the reference PC).

### 8.6 Notifications, sharing and desktop search

- **Notifications**: Windows toasts (AUMID from the MSIX or the MSI's Start-menu shortcut) with actions; Linux through
  the Notification portal (Flatpak) or `org.freedesktop.Notifications`. Kinds: Photos server notifications (§5.5),
  backup finished/failed/paused for long, device detected and import done, film export done, weekly prompts (Apple
  §16.7.3). Archived content never appears; "Hide photo content in notifications" as Apple §8.
- **Sharing to other apps**: Windows share sheet (`DataTransferManager` with the window's interop) for files and links;
  Linux: the Email portal (attachments) and "Copy" (files and links to the clipboard); "Open with…" (OpenURI portal /
  Windows "Open with" dialog) for originals.
- **Desktop search**: KRunner (`org.kde.krunner1`) and the GNOME Shell search provider (`org.gnome.Shell.SearchProvider2`)
  answer with albums, people, places, smart albums and "Search photos for “…”" (Apple §7.23 indexing rules: nothing
  while locked, no archived content, no unnamed or hidden people). Windows: jump-list tasks and recent albums; the MSIX
  build adds Windows Search results through app-content indexing (`.appcontent-ms` files of albums, people and places,
  removed on logout) if the D0 spike confirms it works for this app type.

### 8.7 Drag and drop

- **Into the app**: files and folders from any file manager onto the grid, an album or a sidebar album → upload (and
  add); photos dragged between albums or onto a sidebar album → add (the same file).
- **Out of the app**: photos dragged into a file manager or another app as files. Windows: delayed rendering with
  virtual files (`CFSTR_FILEDESCRIPTOR`/`CFSTR_FILECONTENTS`), so originals download only when dropped. Linux: local
  copies (desktop client copy, offline file, cache) are offered directly; otherwise the drag offers files that are
  downloaded on drop with progress, up to 50 items / 2 GB (beyond that the app suggests Export…).

### 8.8 Wallpaper, lock screen, screensaver, photo frame

- **Wallpaper shuffle** (the Lock Screen album and photo-of-the-day ideas of Apple §15.4, §15.8.4, §16.7.4): choose an
  album, person, memory, favourites or "Photo of the day", an interval (hourly, daily) and the targets — desktop,
  lock screen, both. Windows: `IDesktopWallpaper` (per monitor) and `LockScreen.SetImageFileAsync` (where the API is
  allowed for the build, else desktop only); Linux: the **Wallpaper portal** (desktop and lock screen on GNOME and
  Plasma). Images are prepared at screen size from previews (never archived photos), kept in the app's data folder,
  and the shuffle runs from the tray.
- **Photo frame**: full-screen slideshow of an album or memory (F5 / View › Photo Frame), with the films' transitions,
  clock optional, works offline from cached previews; keeps the display awake while shown.
- **Windows screensaver**: `NextcloudPhotos.scr` installed with the app, settings dialog picks the album; shows cached
  previews of that album (read-only, no network, nothing while app lock is on). Linux desktops no longer take
  third-party screensavers; photo frame covers it.

### 8.9 Add from phone

The desktop counterpart of Continuity Camera: in an album or the Library, "Add from Phone…" creates a temporary
**upload-only public link** (file drop) to the album's upload folder with the stock sharing API (expiry 1 hour, no
listing, optional password), shows it as a QR code and link, watches the folder for arrivals (sync every 5 s while
the dialog is open) and adds arrivals to the album. Closing the dialog deletes the share. Works with any phone browser,
needs `files_sharing` public upload enabled on the server (else hidden).

### 8.10 Updates

MSI: the app checks a signed update feed (Nextcloud's update server, §17) daily and offers download and install;
winget users can update with winget. MSIX: Store updates. Flatpak: Flathub. AppImage: embedded update information
(zsync) for AppImageUpdate and an in-app "Update available" note. Updates never install silently while uploads run.

---

## 9. On-device intelligence

Rule (§2): only what the operating system provides; never our own models; classic image processing is fine. Server
features (Recognize faces and tags, captions, Assistant/TaskProcessing OCR, image analysis, text generation) are used
on every OS exactly as Apple §7.20 — they are the main source everywhere.

| Feature (Apple) | Windows | Linux | Mac (dev) |
|---|---|---|---|
| Live Text / extract text (§7.20, viewer) | `Windows.Media.Ocr` (every PC); Windows AI text recognition on Copilot+ PCs | Server OCR only | Vision |
| Visual Look Up | — | — | — (dropped) |
| Face detection (best shot "eyes open", face-aware square crops) | `Windows.Media.FaceAnalysis.FaceDetector` | Classic heuristics off; crops centre | Vision |
| Subject / background / sky / people masks, Make Sticker, people picking for Remove objects | Windows AI image object extractor / segmentation where available (Copilot+), else unavailable | Unavailable | Vision |
| Photo descriptions (§16.2) | Windows AI image description where available | Server captions only | Server captions only |
| Natural-language search (§16.2, §SR-4) | Rule-based parser; Windows AI language model (Phi Silica) as optional extra where available | Rule-based parser | Rule-based parser |
| Similar photos, best shot ranking, duplicates | Classic: perceptual hashes (dHash/pHash), colour histograms, Laplacian sharpness, exposure statistics | Same | Same |
| Search by meaning (§21.3) | Not built | Not built | Not built |

- Windows AI APIs (Windows App SDK) require package identity and supported hardware: the MSIX build and the MSI with
  its sparse package use them; the app checks availability at runtime (`GetReadyState`), never offers to download
  anything itself, and hides what is not there.
- Results computed on the device stay on the device (as Apple: on-device labels go into the local search index only,
  never uploaded).

---

## 10. Security and privacy

Apple §8, with these desktop rules:

- **Secrets** only in the OS keychain (QtKeychain); never in the database, settings, logs or command lines. Debug login
  via `PHOTOS_DEBUG_LOGIN` (Apple §11.1) only in debug builds.
- **TLS** everywhere; http only after an explicit https failure and a warning; own certificate trust store per host;
  changed certificates as Apple §8.
- **App lock** (optional; timeout immediately/1/5/15 min, and on screen lock): Windows Hello
  (`UserConsentVerifier`), on Linux an **app PIN** (6+ digits or a passphrase) stored as an Argon2id hash in the
  keychain, with a lock-out delay after failed tries; the PIN is also the fallback on Windows when Hello is not set up.
  The **Archive always needs authentication**; on Linux the first visit asks to set the PIN. While locked no window
  shows account content, the tray menu hides account items, search providers answer nothing, the screensaver shows
  nothing, notifications hide photo content.
- **Data at rest**: databases, caches and offline files in the user's app data folder with user-only permissions; the
  app relies on the OS's disk encryption (BitLocker, LUKS) and says so in the privacy notes. Remote wipe and logout
  delete all of it.
- **Flatpak permissions** (minimal): network, Wayland/X11, `xdg-pictures` read-write (watched folders and exports;
  other folders through the FileChooser portal and remembered with the Documents portal), Secret Service, Notification /
  Background / Wallpaper / OpenURI / Email portals, `--device=all` only for USB cameras and phones (justified on
  Flathub, §17), `xdg-config/Nextcloud:ro` for the desktop client's accounts (§5.6), talk names for KRunner/GNOME
  search providers.
- **Public album** access sends no credentials. The initial-state scraper reads only `initial-state-photos-*`.
- No telemetry, analytics or crash upload; diagnostics leave the PC only when the user exports them.

## 11. Accessibility and localisation

- **Accessibility**: Qt Quick accessibility on all controls; the grid and map layer expose per-item
  `QAccessibleInterface`s (label = AI caption if available, else "Photo, <date>, <place>"; position "3 of 120" in the
  viewer); full keyboard operation with visible focus; works with Narrator, NVDA and Orca; high-contrast themes
  (Windows contrast themes, GNOME high contrast, Plasma high-contrast schemes); text scaling follows the system; Reduce
  motion (§6.2). Audit per milestone with Accessibility Insights (Windows) and Accerciser (Linux).
- **Localisation**: all user-visible strings through `qsTr`/`tr` with English source text; `.ts` files synced with
  **Nextcloud's Transifex from the first release** (resource `nextcloud-photos-desktop`, `.tx/config`, the Nextcloud
  translation bot); plurals with `%n`; RTL via `LayoutMirroring`; dates, numbers and units from `QLocale`; country names
  from `QLocale`. Strings that are the same as in the Apple app keep the same English wording (Transifex memory helps
  translators). Untranslated languages fall back to English.

## 12. Performance budgets

Measured on two **reference PCs** with a 100 000-item library: a mid-range Windows 11 laptop (Intel Core i5-1235U or
AMD Ryzen 5 7530U, 16 GB, NVMe, integrated graphics, 1080p at 125 %) and the same class of laptop running Fedora
(GNOME, Wayland). The Mac (M1) numbers are for development only.

| Metric | Budget |
|---|---|
| Cold start → cached timeline visible | < 1.5 s |
| Grid scrolling | no dropped frames at 60 Hz (and 120 Hz where available) during normal scrolling; while scrubbing, tiles show blurhash then preview |
| Click → viewer shows 1024 preview (cached) | < 150 ms; uncached on LAN/Wi-Fi < 600 ms |
| Local file opened as default viewer (24 MP JPEG) | < 300 ms to first picture |
| Initial index of 100 000 items | first screen < 3 s, complete < 10 min, usable throughout |
| Incremental sync, no changes | 1 request per source root, < 500 ms |
| Memory while scrolling | < 600 MB resident, GPU textures < 512 MB |
| Local search/filter over 100 000 items | < 100 ms |
| Map with 50 000 geotagged photos | clustering < 200 ms per region change |
| Backup scan of 100 000 local files (unchanged) | < 30 s, CPU < 1 core |
| Editor slider → updated preview (24 MP, GPU path) | < 33 ms |

Benchmarks (Qt Test `QBENCHMARK`) for store queries and domain algorithms on a synthetic 100 000-item index run in CI.

## 13. Testing

- **Unit tests** (Qt Test) for every library. **Parity tests** port the Apple app's `PhotosDomain` tests and the web
  app's spec cases (Apple §11.1) with the same inputs and expected outputs: day grouping, stacks, memories, films plan,
  duplicates, clean-up, search parsing, best-shot rules, cache importance, deep links.
- **XML tests**: request builders against golden bodies, parsers against recorded responses
  (`tests/fixtures/<server>/`).
- **Edit-rendering tests**: CPU and GPU renderers against the Apple app's golden renders (§7.3).
- **Integration tests** (opt-in via `PHOTOS_IT_SERVER`, `PHOTOS_IT_USER`, `PHOTOS_IT_PASSWORD`, as the Apple app):
  against a **stock-Photos server** (upstream release, e.g. the `nextcloud:33` image or the local test server) for
  every fallback, and the **extended test server** (devel) for the extended features. Never commit credentials.
- **UI tests**: Spix-driven smoke tests by QML `objectName` (launch with debug login, timeline scroll, open viewer,
  create album and add photos, share link, upload, backup first run with a seeded folder, offline mode, app lock) on
  Windows and Linux (KDE and GNOME looks) in CI (Linux under a headless Weston/Xvfb session), with screenshots kept as
  artefacts.
- **Backup dedup tests**: Apple §11.1 fixtures plus Windows camera-roll naming, OneDrive placeholders, Android
  `PXL_`/`IMG_YYYYMMDD_` names, files moved between watched folders, files inside a desktop-client sync folder.
- **Where**: Windows 11 ARM VM and a Linux desktop VM (Fedora GNOME; a KDE Neon/Fedora KDE session) on the Mac for
  manual checks and screenshots; GitHub Actions Windows and Ubuntu runners for builds, unit, integration (with a
  Docker Nextcloud on Linux) and UI smoke tests; the devel server for Linux builds and headless tests when Actions is
  unavailable. A manual test plan (`docs/test-plan.md`) per release covers each platform and look, light/dark, high
  contrast, Narrator/Orca, 4K and fractional scaling, large libraries, slow network, maintenance mode, expired app
  password, remote wipe, device import with a real camera and phone.

## 14. Packaging

| Package | Contents and notes |
|---|---|
| **MSI** (WiX) | x64 and ARM64; per-user and per-machine; Qt and libraries deployed with `windeployqt`; Explorer command DLL and sparse package (package identity for the share target, Windows AI APIs and the modern context menu); `.scr`; file associations and capabilities for Default apps; Start-menu shortcut with the AUMID; signed (§17). |
| **winget** | Manifest in `packaging/windows/winget`, submitted to `microsoft/winget-pkgs` per release. |
| **MSIX** (Microsoft Store) | Same binaries; full package identity, `StartupTask`, share target, app-content indexing; Store listing in all Transifex languages. |
| **Flatpak** (Flathub) | `com.nextcloud.photos`, KDE runtime (Qt 6 + KF6: Kirigami available for the KDE look), modules for libheif, LibRaw, Exiv2, libultrahdr, libgphoto2, libmtp, QtKeychain, minizip-ng; FFmpeg from the runtime's codecs extension; metainfo with screenshots; permissions as §10. |
| **AppImage** | x86_64 and aarch64, built with linuxdeploy + the Qt plugin on the oldest supported distro baseline; bundles KF6 parts it needs; update information embedded. |
| **macOS** | Unsigned `.app` for development (`cmake --build` + `macdeployqt` on demand). Not distributed. |

Release builds are reproducible from tags in CI; versions follow SemVer, the same number on all packages.

## 15. Engineering conventions

- Repo **github.com/nextcloud/photos-desktop**, default branch `main`; this spec lives in `docs/SPEC.md` there (the
  local folder `~/Documents/Nextcloud/photos-qt` is the working clone) and is the copy to update; `docs/STATUS.md`
  records what is built and how it was verified (as in the Apple repo).
- Small PRs (one feature or fix), conventional commit subjects (`feat(grid): …`), DCO sign-off, SPDX header in every
  file: `SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors`,
  `SPDX-License-Identifier: GPL-2.0-or-later`. Code taken from nextcloud/desktop keeps its original headers.
  Code ported from the Apple app names its source file in a comment (`// Ported from photos-apple: PhotosDomain/…`).
- All work as PRs against `main`; never push to `main`.
- CI (GitHub Actions): build Windows (x64, ARM64 cross) and Linux (x86_64), unit tests, clang-tidy, clang-format,
  qmllint, REUSE lint, translation extraction check; nightly integration and UI tests; release workflow builds and signs
  all packages. If Actions is blocked, the same scripts run locally (`tools/ci-local.sh`) on the VMs and the devel
  server.
- Server-side work for `SERVER-COMPANION.md` goes to the Photos server repo as for the Apple app (and only when a
  feature cannot work otherwise).

## 16. Milestones

Each milestone ends with its requirements on **Windows and Linux (KDE and GNOME looks)**, tests green, the manual test
plan done against the extended test server and a stock-Photos server, installable packages (MSI and Flatpak at least),
and a short demo note with screenshots of each platform.

### D0 — Foundation
Repo, CMake presets, vcpkg/Flatpak dependencies, CI, lint, REUSE, licence; the four platform looks with their base
components (§6.2) and the icon map; Brand; login (Login Flow v2 in the browser, pasted links, desktop-client accounts,
self-signed trust, client certificates), accounts (add, switch, remove with revocation, wipe), user agent, policies;
feature detection incl. initial-state scraper; networking with DAV builders/parsers; store, migrations, observed
queries; logging; single instance and command line; empty shell with sidebar, Settings skeleton. **Spikes** (written
up in `docs/`): Windows Search app-content indexing, sparse package for the MSI, lock-screen API from a desktop app,
Flatpak access to the desktop client's config, Spix on Wayland.
**Accept:** log in to the extended test server, a stock NC 33 and a self-signed server on Windows, KDE and GNOME;
Settings › Advanced shows the detected server features for each.

### D1 — Browse and view
Index (initial, incremental, reconciliation), timeline with stacks, `PhotoGrid` (sections, scrubber, zoom levels,
selection, keyboard), previews and caches with WebP storage, viewer (progressive loading, zoom, HDR, Live Photos,
video streaming), info panel, favourite, delete, export, the filter menu, desktop-client local copies (§5.6), Settings
library section.
**Accept:** 100k synthetic-index benchmarks pass on the reference PCs; library browsable offline after the first sync;
offline favourites/deletes sync later; originals of a synced folder open without download.

### D2 — Albums, sharing, upload, offline, desktop integration
Albums, sharing, public links (open without an account), manual upload, drag & drop in and out, Send to, file-manager
menus, share sheet, offline albums and smart offline, the default image viewer (§8.5), notifications plumbing.
**Accept:** as Apple M2, from Windows and Linux; an album's photos dragged into Explorer arrive as originals; a local
JPEG opened from Dolphin/Nautilus/Explorer shows "On your Nextcloud ✓" when it is.

### D3 — Backup and device import
§8.1–§8.3 complete: sources, ledger, all dedup layers, backup you can see, large files, tray, start at login, device
import (mass storage, MTP, PTP) with automatic import and delete-after-upload, free up space.
**Accept:** on a PC whose Camera Roll was partly uploaded by the Android app, the Apple app ("Most compatible") and the
web, the first run uploads **zero duplicates** and **all missing** photos; an Android phone and a camera import over
USB on Windows and Linux; backup survives sleep and restarts.

### D4 — Discover
Places and map (OSM default, configurable), people, tags, folders, Shared with you, memories and On this day, search,
filters, smart albums and the builder, archive and app lock (Hello, PIN), notify_push/polling notifications, KRunner
and GNOME search providers, Windows jump lists (and app-content indexing if the spike succeeded).
**Accept:** web-parity checklist (Apple Appendix A) green on the extended server; graceful hiding on a stock NC 33.

### D5 — Editing
Edit recipes v1 and v2 complete (§7.3): editor with all adjustments, curves, HSL, masks (where the OS can), noise, RAW,
Live Photo effects, remove objects, undo history, copy/paste edits, presets, batch, "Apply edits to the file",
metadata editing (date, place, batch fixes, GPX), Image › Rotate, external editors.
**Accept:** golden-render tests pass; an edit made on an iPhone looks the same on Windows and Linux, is changed there
and looks the same back on the iPhone.

### D6 — Advanced
Recently deleted, duplicates and Clean up, captions, OCR/Live Text equivalents, video renditions, Insights/stats,
culling (loupe, filmstrip, compare, ratings and flags), imports (Google Takeout, iCloud, others), folder rules.
**Accept:** Apple §15.2 and §15.7 scenarios pass on Windows and Linux.

### D7 — Delight
Memory films and export, Year in Review, through the years, film styles, then and now, travel globe, collages and
cards, stickers (where the OS can), photo of the day, wallpaper and lock-screen shuffle, photo frame, Windows
screensaver, postcards, family library, weekly prompts, add from phone, colour from the photo, living covers, guest
mode, command palette and natural-language search.
**Accept:** every row of §7.1 marked Same/Adapted is implemented; dropped rows documented.

### D8 — Motion, caching, polish and release
Apple §17 motion in the shared views, §18 importance-aware cache in full, §19 sidebar editing, accessibility audit
(Narrator, NVDA, Orca), all Transifex languages, performance measured on the reference PCs (`docs/PERFORMANCE.md`),
updater, Store and Flathub submissions, release checklist.
**Accept:** budgets of §12 met; no accessibility blockers; MSI/winget, Microsoft Store, Flathub and AppImage releases
published.

### D9 — Later options (not part of parity)
Windows Widgets Board widget, Plasma widget, a GNOME Shell extension for the tray if needed, deb/rpm packages if asked
for, rounds of the Apple app after e246d43.

## 17. Prerequisites and open items (need Nextcloud GmbH)

1. Create **github.com/nextcloud/photos-desktop** (public, GPL-2.0-or-later `LICENSE`, REUSE).
2. **Windows code signing** (EV certificate or Azure Trusted Signing) for MSI, sparse package, DLLs and `.scr`.
3. **Microsoft Store** account access, reserve "Nextcloud Photos", confirm the MSIX identity and AUMID.
4. **Flathub**: submit `com.nextcloud.photos`, verify the `nextcloud.com` domain; agree the `--device=all` and
   `xdg-config/Nextcloud:ro` permissions with Flathub reviewers.
5. **Update feed** for MSI and AppImage (Nextcloud's update server or GitHub releases).
6. **Codecs and patents**: HEVC/H.264 decode in the shipped FFmpeg, H.264 encode for film export (Windows Media
   Foundation encoder vs FFmpeg), HEIC via libde265 — confirm what Nextcloud may distribute; fall back to the OS's
   codecs where needed.
7. **Map tiles**: whether the default may stay `tile.openstreetmap.org` (usage policy) or Nextcloud provides a tile
   server/provider for its apps.
8. **Transifex**: create the resource `nextcloud-photos-desktop` and add the repo to the translation bot.
9. Linux **policies** inside Flatpak (where an admin puts `policy.json` so the sandbox can read it).
10. A test server with **Recognize** and an **Assistant/TaskProcessing** provider (as Apple §14.6), and a Copilot+ PC
    (or ARM64 VM with the Windows AI APIs available) to check §9's Windows AI features.

---

## Appendix A — Platform service map

| Need | Windows | Linux (KDE) | Linux (GNOME and others) | macOS (dev) |
|---|---|---|---|---|
| Controls style | FluentWinUI3 | org.kde.desktop + Kirigami | Own Adwaita style | macOS |
| Secrets | Credential Manager | KWallet / Secret Service | Secret Service (GNOME Keyring) | Keychain |
| Notifications | WinRT toasts | Notification portal / freedesktop | Notification portal / freedesktop | — (log) |
| Tray | Notification area | StatusNotifierItem | AppIndicator (extension) or none | Menu bar icon |
| Autostart, background | Run key / StartupTask | XDG autostart / Background portal | XDG autostart / Background portal | Login item (dev, off) |
| Open URL / file | ShellExecute | OpenURI portal / xdg-open | OpenURI portal / xdg-open | NSWorkspace |
| Share | Share sheet (DataTransferManager) | Email portal, clipboard | Email portal, clipboard | — |
| File manager hook | IExplorerCommand, Send to | Dolphin service menu | Nautilus extension / script | — |
| Desktop search | Jump lists, app-content indexing (MSIX) | KRunner | GNOME Shell search provider | — |
| Wallpaper / lock screen | IDesktopWallpaper / LockScreen API | Wallpaper portal | Wallpaper portal | — |
| Devices | WPD, device notifications | UDisks2, libgphoto2, libmtp | UDisks2, libgphoto2, libmtp | Mass storage only |
| Folder watching | ReadDirectoryChangesW | inotify | inotify | FSEvents (via Qt) |
| App lock | Windows Hello, PIN fallback | App PIN | App PIN | Touch ID / password |
| OCR | Windows.Media.Ocr, Windows AI | Server only | Server only | Vision |
| Metered network | QNetworkInformation | QNetworkInformation (NetworkManager) | QNetworkInformation (NetworkManager) | QNetworkInformation |
