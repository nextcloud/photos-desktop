# Status

What is built and how it was verified, against [SPEC.md](SPEC.md). Updated with every change that moves a status.

Legend: ✅ built and verified (how is said) · 🟡 built, not fully verified · ⬜ not built yet.

Last update: 2026-11-28 (round 1 merged; round 2: photographer, capture, Linux polish, ambient (delight-a), organize, packaging, films, creative/family (delight-b) and editing 2 merged — round 2 complete).

## Platforms

| Platform | Build | Tests | Run |
|---|---|---|---|
| macOS 27 (dev) | ✅ Homebrew Qt 6.12 | ✅ 61/61 suites (`-Werror`) | ✅ against the local test server (all pages below seen via the automation hook) |
| Linux | ✅ devel server, Ubuntu 26.04, Qt 6.10.2, GCC 15, no warnings | ✅ 47/47 suites before the last merges, `-Werror` clean (devel, with GPU, FFmpeg, gphoto2, minizip, Quick 3D); CI (Ubuntu 24.04) on every push | ✅ under Xvfb: every round-1 and round-2 page in the GNOME (light/dark) and KDE looks; also real GNOME Shell 50 and KWin 6 Wayland sessions (headless) |
| Windows 11 | ✅ CI (MSVC 2022, Qt 6.10.1; release builds with libheif/LibRaw/Exiv2/QtKeychain) | ✅ all suites in CI, plus Windows-only tests on a real desktop session (watching, policies, platform layer, screensaver, D3D11/WARP GPU, FFmpeg exports) and an installed-app job (MSI install, `.scr`, tray, self-upgrade to a newer MSI) | 🟡 never run by a person (owner's choice) |

## D0 — Foundation

| Item | Status | Notes |
|---|---|---|
| Repo, CMake, licences, REUSE, CI (Linux/Windows/macOS + REUSE) | ✅ | Warnings are errors on Linux, macOS and Windows (C4702 from Qt headers off) |
| Networking, DAV/OCS, Photos API, initial-state scraper, feature detection | ✅ | Unit tests + local servers |
| Login Flow v2 in the browser, pasted links, desktop-client accounts, certificates | ✅ | Browser flow end to end (headless Chromium), trust dialog over a self-signed HTTPS front, desktop client 4.x accounts offered |
| Accounts (add, switch, remove with revocation, remote wipe) | ✅ | Revocation and remote wipe verified on :8089 (wipe locally, then confirm) |
| Secrets in the keychain (QtKeychain) | 🟡 | Mac debug builds use a file store |
| Store, migrations (v11), change notifications | ✅ | Unit tests incl. 100k items |
| Diagnostics: redacted rotating log, export | ✅ | Mac |
| Policies (registry / policy.json) | ✅ | `policy.json` on Linux, all keys enforced; registry (HKCU/HKLM, any case, machine over user) verified on Windows CI |
| Platform looks, menus, icons | ✅ / 🟡 | macOS ✅; Linux ✅ under Xvfb: GNOME header bar with client-side decorations (button layout from GNOME's setting, rounded corners), libadwaita-style controls (`Nextcloud.Photos.Adwaita` on top of Fusion), KDE Show Menubar (Ctrl+M), theme icons checked against Adwaita 50 / Breeze 6; Windows look not seen |
| Translations (English plurals; Transifex resource ⬜) | 🟡 | `tools/fill-english-plurals.py` after `update_translations` |

## D1 — Browse and view

| Item | Status | Notes |
|---|---|---|
| Sync (initial, incremental, favourites, reconciliation with mass-delete guard) | ✅ | Reconciliation and the mass-delete guard verified on :8089; targeted walk of changed folders (Apple §22.4.2; delete, move, folder removal on :8089) |
| Outbox: optimistic, up to 5 in parallel, ordered per file and per album, back-off, 423 | ✅ | Unit tests; 8 favourites with 5 in flight |
| Photo grid, sections, zoom, rubber band, keyboard, badges, BlurHash placeholders | ✅ | |
| Previews: memory/disk cache, WebP storage (−18.8 %), local thumbnails (libheif, LibRaw) | ✅ / 🟡 | Also for HEIC/RAW in grids when the server has no preview; local video poster frames (AVFoundation on the Mac ✅; FFmpeg on Linux ✅ after a demuxer-thread crash fix; at most 16 MiB of byte ranges per video, none on metered connections) |
| Viewer: progressive loading, zoom, info, edited renditions, filmstrip | ✅ | Info panel: rating and flag, camera and exposure, mini map, albums/people/tags opening their pages, Adjust Date…/Set Location… in place; filmstrip (T) shared with the culling view; GNOME window buttons in the window's corner (in the info panel's header when it is open) |
| Video: byte-range streaming, renditions | ✅ | Streaming on Darwin and FFmpeg (Linux); renditions converted, downloaded and played (forced with `NCP_VIDEO_FORCE_RENDITION=1` against :8091) |
| Live Photos | ✅ | Badge, viewer motion, editor Live/Loop/Bounce/Long Exposure (Mac; test data on :8089) |
| Desktop-client synced copies (§5.6) | ✅ | Real client 4.0.6 on Linux: copies used also while it holds its journal, synced files never uploaded manually or by backup |

## D2 — Albums, sharing, upload, offline, desktop integration

| Item | Status | Notes |
|---|---|---|
| Albums (create, rename, delete, add/remove, cover) | ✅ | |
| Sharing: collaborators, public link (merge with the server's list) | ✅ | Local server, second user |
| Public album window without an account | ✅ | |
| Deep links `nextcloudphotos://`, web links | 🟡 | Parser ✅; routing via automation; Windows registration in the MSI template only |
| Manual upload (PUT, chunked v2, checksum, never overwrite, folders, into album) | ✅ | 26 MB chunked, collisions, cancel/retry |
| Transfers view, header indicator, sidebar summary | ✅ | |
| Upload dialog of §8.4 (account/folder/album, "upload without asking") | ✅ | Mac: dialog, server folder browser, New Folder, upload into the chosen folder; account switch with two accounts not tried |
| Drag and drop in/out | 🟡 | Out: local copies directly, Windows virtual files (download on drop), also from the viewers; data unit-tested and checked by automation; real mouse drops not run |
| Command line `--upload`, files to the running instance | ✅ | |
| File-manager integration (.desktop, Dolphin, Nautilus) | 🟡 | Linux installers verified, app icon and metainfo installed; Windows: Send to and classic verbs (MSI; installed, launched and uninstalled in CI: five launches → one dialog), IExplorerCommand and share target (MSIX manifest checked); Explorer and the share sheet not run by a person |
| Local viewer as default image viewer | ✅ / 🟡 | Live pairs, lossless JPEG rotate (a rotated copy in desktop-client sync folders, §5.6), Show in Library, no sync before the first picture — seen on macOS; Windows/Linux not run |
| Offline albums, places, selections; badges; Settings › Storage; smart offline | ✅ / 🟡 | Smart offline (Apple's policy, 1/5/20 GB, previews or originals; default Small 1 GB like the Apple app) verified on :8089; downloads wait for an unmetered connection; metered and power-saving paths not exercised |

## D3 — Backup and device import

| Item | Status | Notes |
|---|---|---|
| Sources, exclusions, online-only, desktop-client folders | 🟡 | macOS verified; Windows attributes and paths unverified |
| Ledger, 5 dedup layers, first-run summary | ✅ | 33 unit tests; test server: 4 matched, 2 uploaded, 0 duplicates; hash layer (companion) untested |
| Uploads (PUT, chunked resume) | ✅ | One uploader (`net::Uploader`) for manual uploads and backup; chunked resume unit-tested, ≥ 100 MB not run against a server; fixed: a pass no longer starts inside a running pass (double uploads) |
| Folder watching | ✅ / 🟡 | inotify and the poll fallback verified on Linux (watch-limit fallback not run); ReadDirectoryChangesW verified on Windows CI (create, rename, delete, subfolders, overflow, root removed); Mac keeps QFileSystemWatcher |
| Backup page, Settings › Backup, "not backed up yet" | ✅ | Not-backed-up photos in the Library timeline with badges, Back Up Now on a selection (Mac) |
| Device import (cards, cameras, phones) | 🟡 | UDisks2 with a loop-mounted card, polling fallback and gphoto2 import verified on Linux; gphoto2 Directory Browse on the Mac; Windows volume notifications and DCIM detection verified with a VHD on CI; WPD only without a device; no real device |
| Tray, keep running, start at login | ✅ / 🟡 | macOS; Linux XDG autostart, tray via StatusNotifierItem on KWin 6 (GNOME has none without the AppIndicator extension); Windows tray, menu, balloon and start at login on CI |
| Free up space, bandwidth limit, back up a selection | ✅ | Free up space (Mac, to the trash, server re-checked per file); back up a selection; bandwidth limit for uploads, backup and file downloads (automatic on metered connections) |

## D4 — Discover

| Item | Status | Notes |
|---|---|---|
| Places map (OSM, configurable tiles, clustering, region grids) | ✅ | 50k points in 4–8 ms |
| People (Recognize) | ✅ | Recognize 13.2.1 on :8089: people page, person page, rename |
| Tags (pages, assign/unassign/create via outbox) | ✅ | |
| Folders browser | ✅ | Offline fallback verified |
| Memories, On this day, strip, Save as Album | ✅ | Ported engine with Apple test cases |
| Search with chips, suggestions, rule-based parser; smart albums on this device | ✅ | Rule builder (All/Any/None, negation, live count); camera and lens conditions over Insights' EXIF; synced through `/.nextcloud-photos/smart-albums.json` with the Apple app (records and tombstones kept; Apple-only conditions kept but match nothing here); ratings filter ✅ |
| Command palette | ✅ | |
| App lock and Archive (PIN; Touch ID / Windows Hello) | 🟡 | PIN seen; Touch ID not triggered; Hello "not available" path on CI (no real Hello); lock on session lock (Windows hook, simulated) |
| Notifications (notify_push / polling) | ✅ / 🟡 | Polling with the Notifications app on :8089, activation opens the page; GNOME Shell shows them; notify_push not run |
| KRunner / GNOME search providers | ✅ | Called with gdbus on Linux: results and activation verified |

## D5 — Editing

| Item | Status | Notes |
|---|---|---|
| Recipes v1/v2, storage, sync, conflicts, revert | ✅ | Unit tests + local server; Apple-made recipes shown |
| CPU renderer | ✅ | 79 golden renders from the Apple app (`test_editgolden`): every case mean ΔE ≤ 1.0; 12 cases have a raised max with a reason; auto-enhance informational. Filters and some tones use tables fitted to Apple's output (`EditFittedData.cpp`, decision pending) |
| GPU renderer | ✅ / 🟡 | Editor live preview and viewer (QRhi shader; needs GL 3.3/ES 3); compared with the CPU via Metal (viewer mean ΔE 0.14–0.51) and Linux GL (editor); viewer on Linux GL ✅ (ΔE 0.29); D3D11/WARP editor and scene-graph node ✅ (mean ΔE ≤ 0.04; mask upload bug fixed on all platforms) |
| Editor (Adjust, Crop, Filters, Curves, Color, Masks, Remove brush, Presets shared with the Apple app, batch apply) | ✅ | RAW and Live panels ✅ (real RAW files and Live Photos on :8089; long exposure reads frames through AVFoundation on the Mac) |
| Apply to file, Restore Original, Save as Copy, Image ▸ Rotate | ✅ | |
| External editors ("Edit in…") | 🟡 | Save-and-upload path tested; a real third-party editor not launched; Windows/Linux editor discovery unverified |

## D6 — Advanced

| Item | Status | Notes |
|---|---|---|
| Recently deleted | ✅ | |
| Metadata editing (date, location, batch), Rename… with patterns, location from a photo | ✅ | Map picker in Adjust Location… (click or drag the pin; tiles only, no place search) |
| Clean up (duplicates, large videos, screenshots, similar shots) | ✅ | |
| Culling (ratings, flags, culling view, loupe, focus/clipping overlays, compare) | ✅ | Ratings are the Apple app's tags (`★`…`★★★★★`, `Pick`, `Rejected`); rating keys in the import window not tried |
| Similar photos, Insights | ✅ | |
| Import Library… (Google Takeout, iCloud Photos exports, folders; ZIP parts read in place) | 🟡 | Mac against :8089 with a fake Takeout; iCloud only in unit tests; three uploads at a time (24 photos 7.0 → 5.3 s) |
| Folder rules (date folders, albums; lease shared with the Apple app, log) | ✅ | Mac against :8089 |
| GPX/KML geotagging (clock offset, preview map, undo) | ✅ | Mac against :8089 |

## D7 — Delight

| Item | Status | Notes |
|---|---|---|
| Memory films (plan, Ken Burns, styles, synthesised scores, player) | ✅ | Mac against :8089 incl. inline video, Live shots and map flights (fixed: an unlocated video between stops dropped the flight) |
| Export as video (MP4 H.264/HEVC + AAC, 1080p/720p) | ✅ / 🟡 | Mac via AVAssetWriter incl. video and Live clips; Linux via Qt's FFmpeg backend (YUV 4:2:0 H.264/HEVC + AAC, ffprobe checked), also Then and Now; Windows FFmpeg H.264 + AAC on CI |
| Year in Review (cards, film, card video, PNGs) | ✅ | Pet/snow/beach cards need labels |
| Through the years | ✅ | With Recognize's face boxes on :8089 |
| Own music (cut to its beat), videos' sound in exports, start paused with a screen reader | ✅ | Mac; Windows screen-reader flag verified on CI |
| Photo of the day | ✅ | |
| Wallpaper and lock-screen shuffle | 🟡 | Mac dry run only; Linux: the GNOME Wallpaper portal set the background for real (asks once); Windows `IDesktopWallpaper` and LockScreen (also unpackaged) set and read back on CI |
| Photo frame (keeps the display awake) | ✅ | Mac; Linux Inhibit (ScreenSaver and portal) |
| Windows screensaver (`NextcloudPhotos.scr`) | ✅ | `/s`, `/p`, `/c` on CI; shipped in MSI/MSIX; "Use as Screen Saver…" in Settings |
| Add from phone (QR, upload-only link, one hour) | ✅ | :8089 |
| Colour from the photo, living covers | ✅ | No Live Photo or depth covers |
| Guest mode | ✅ | PIN path; system authentication not triggered |
| Collages and cards | ✅ / 🟡 | JPEG/PNG and print-size PDF, Save to Nextcloud, Create Card from memories, Create Collage from albums; Print dialog not run |
| Postcards (send as link with note, e-mail, save) | 🟡 | Send verified on :8089; Linux e-mail portal run with the mailto fallback; Windows/Mac use mailto |
| Stickers (book in the Apple format, manual cut-out, clipboard, person packs) | ✅ / 🟡 | Mac; person packs start from a head-and-shoulders outline; Windows AI cut-out is a stub |
| Then and now (spots, compare, time-lapse, video export) | ✅ / 🟡 | "Same view" by greyscale signatures (no ML); MP4 export verified on the Mac and Linux (FFmpeg) |
| Travel globe and countries | 🟡 | Qt Quick 3D globe (also on Linux/llvmpipe) with a flat-map fallback; countries via an opt-in Nominatim lookup (the test server has no country codes) |
| Weekly prompts | ✅ / 🟡 | Album add and Linux notification verified; reminder only while the app runs |
| Family library (suggestions, move/copy) | ✅ | Day/place and members rules, copy and move verified |

## D8–D9

| Item | Status | Notes |
|---|---|---|
| Package builds: MSI, MSIX (unsigned), AppImage (zsync), Flatpak | 🟡 | Built and started in CI by the release workflow; signing, Store and Flathub submission ⬜ |
| Updater (MSI and AppImage; signed feed or GitHub releases) | ✅ / 🟡 | MSI self-upgrade from a local feed verified on CI (per-user); no Nextcloud feed/key/release yet |
| Motion (Apple §17; one Reduce Motion source) | 🟡 | Built (viewer zoom from the tile, page transitions, hovers per platform); checked by state, never watched on screen; Windows not seen |
| Importance-aware cache (Apple §18) | ✅ | Importance tiers and size pools, trim off the main thread (200k files 7.9 s), memory-pressure relief, Settings › Storage limit; unit tests |
| Editable sidebar (Apple §19) | ✅ | Pin, hide, reorder (Move Up/Down and drag; drag tested through automation, no real mouse), per account; Mac and GNOME |
| Accessibility audit | 🟡 | Built-in audit (`a11y-audit`): 0 unnamed/role/keyboard findings on the Mac and in the Linux looks; Orca's AT-SPI tree checked on Linux; Narrator/NVDA not run — `docs/ACCESSIBILITY.md` |
| Performance (§12 budgets) | 🟡 | 100k items: cold start 0.8 s, scrolling without dropped frames (Mac, devel); memory 0.83–1.05 GB Mac footprint (was 1.0–1.17; CPU side ~400 MB, our textures < 70 MB, Metal itself ~170 MB); reference PCs not measured — `docs/PERFORMANCE.md` |

## Known small issues

- Windows look on the Mac: the selected Map segment's text looks dimmed. (The elided "Curves" tab is probably fixed by
  the shared editor tab widths; not seen.)
- Server limits: Photos drops dates before 1970 (shows the upload date); no server EXIF for RAW/HEIC (Insights misses RAW cameras); `.cr3` has no MIME type. Written up as issues to file in [UPSTREAM.md](UPSTREAM.md).
- Fixed in round 4: PhotoGrid width binding loop, Travel dialog loop, KDE Undo/Redo dimming, batch-preset button order, GNOME Then and Now icon, Live badge on bright photos, RAW panel wording.
- Fixed in round 2: Highlights slider position, `selectionAllFavorite`, the delete dialog's binding loop, pages left
  alive after navigation (dialogs stayed on screen).

## Decisions made while building (already in SPEC.md)

- §3.1: no QCoro; blocking calls on worker threads.
- §6.2: platform chrome by `Theme.desktop` instead of QML file selectors.
- §4.2: data folder `nextcloud-photos`, never the desktop client's `Nextcloud` folder.
- Schema migrations: 2 backup ledger, 3 offline selections, 4 edit recipes, 5 smart albums, 6 culling marks, 7 organize (smart album rules, folder rules, import journal), 8 family decisions, 9 camera make/model, 10 cache importance, 11 targeted sync walk and smart offline.
