# Status

What is built, how it was verified, and what is open, against the milestones of [SPEC.md](SPEC.md#13-milestones-v1)
(D0–D6) and its [roadmap](SPEC.md#14-roadmap-after-v1) (R1–R13). Updated with every change that moves a status.

Since 2026-12-03 the spec follows the code (the owner's decision, noted at the top of SPEC.md): the code is the v1 base,
features beyond v1 that are already built are listed under
[Implemented ahead of the milestones](#implemented-ahead-of-the-milestones), and v1 items that are not built yet are
marked ⬜ in their milestone and collected under [Open v1 items](#open-v1-items).

Legend: ✅ built and verified (how is said) · 🟡 built, not fully verified · 🔧 in progress · ⬜ not built yet.

Last update: 2026-12-03 (rewritten against the 2026-11-30 spec's milestones; the evidence is that of the rounds up to
2026-11-28 unless a row says otherwise).

## Platforms

| Platform | Build | Tests | Run |
|---|---|---|---|
| macOS 27 (dev) | ✅ Homebrew Qt 6.12 | ✅ every suite registered in `tests/CMakeLists.txt` (67 on 2026-12-06; `ctest -N` counts them), `-Werror`, `scripts/check.sh`; also under ASan/UBSan (`asan` preset) | ✅ against the local test server (all pages below seen via the automation interface) |
| Linux | ✅ devel server, Ubuntu 26.04, Qt 6.10.2, GCC 15, no warnings; CI (Ubuntu 24.04, Qt 6.10.1) on every push | ✅ all suites in CI with `-Werror`; on devel 47/47 suites on 2026-11-28, before the round-2 merges (with GPU, FFmpeg, gphoto2, minizip, Quick 3D) | ✅ under Xvfb: every round-1 and round-2 page in the GNOME (light/dark) and KDE looks; also real GNOME Shell 50 and KWin 6 Wayland sessions (headless) |
| Windows 11 | ✅ CI (MSVC 2022, Qt 6.10.1; release builds with libheif/LibRaw/Exiv2/QtKeychain) | ✅ all suites in CI, plus Windows-only tests on a real desktop session (watching, policies, platform layer, screensaver, D3D11/WARP GPU, FFmpeg exports) and an installed-app job (MSI install, `.scr`, tray, self-upgrade to a newer MSI) | 🟡 never run by a person (owner's choice) |

## D0 — Foundation

| Item | Status | Notes |
|---|---|---|
| Repo, CMake, presets, licences, REUSE, CI (Linux/Windows/macOS + REUSE), `scripts/check.sh` / `check.ps1` | ✅ | Warnings are errors on Linux, macOS and Windows (C4702 from Qt headers off); `NCP_WARNINGS_AS_ERRORS` on by default; `CMakePresets.json` (`dev-debug`, `release`, `ci`, `asan`, `release-all-deps`); a conservative `.clang-tidy`; hardening options (`NCP_HARDENING`); CI also has lint, sanitizer and `--self-test` steps and a qmllint ratchet (2026-12-06: written, not yet run on GitHub) |
| `vcpkg.json` with a pinned baseline (SPEC §3.1) | 🟡 | Manifest with vcpkg's 2026.10.16 baseline; CI and the release workflow install from it (2026-12-06: resolved with `vcpkg install --dry-run` on the Mac, not yet run on Windows) |
| `Brand` type (SPEC §4.9) | ⬜ | Branding values are still written where they are used |
| Networking, DAV/OCS, Photos API, initial-state scraper, feature detection | ✅ | Unit tests + local servers |
| Login Flow v2 in the browser, pasted links, desktop-client accounts, certificates | ✅ | Browser flow end to end (headless Chromium), trust dialog over a self-signed HTTPS front, desktop client 4.x accounts offered |
| Accounts (add, switch, remove with revocation, remote wipe) | ✅ | Revocation and remote wipe verified on :8089 (wipe locally, then confirm) |
| Secrets in the keychain (QtKeychain) | 🟡 | Mac debug builds use a file store; a release package (`NCP_DEV_OVERRIDES=OFF`) cannot be built without QtKeychain and never uses the file store |
| Store, migrations (v11), change notifications | ✅ | Unit tests incl. 100k items |
| Diagnostics: redacted rotating log, export | ✅ | Mac |
| Policies (registry / policy.json) | ✅ | `policy.json` on Linux, all keys enforced; registry (HKCU/HKLM, any case, machine over user) verified on Windows CI |
| Single instance, command line (`--minimized`, `--upload`, `--self-test`, links and files) | ✅ | Five launches at once → one instance (Windows CI) |
| Automation interface (SPEC §11.3) | ✅ | Debug builds; release builds with `NCP_AUTOMATION=1` (CI's installed-app job); commands in `src/ui/qml/Automation.qml` and `OverlaysAutomation.qml` |
| Platform looks, menus, icons | ✅ / 🟡 | macOS ✅; Linux ✅ under Xvfb: GNOME header bar with client-side decorations (button layout from GNOME's setting, rounded corners), libadwaita-style controls (`Nextcloud.Photos.Adwaita` on top of Fusion), KDE Show Menubar (Ctrl+M), theme icons checked against Adwaita 50 / Breeze 6; Windows look not seen |
| Mica backdrop on Windows (SPEC §6.3) | ⬜ | |
| PhotoGrid (custom `QQuickItem`, 100k items) | ✅ | See D1 and [PERFORMANCE.md](PERFORMANCE.md) |
| QML tests (SPEC §11.1) | 🟡 | `test_qml_components` (shared components, Qt Quick Test) and `test_app_routes` (the built app: every route, QML errors, the accessibility audit on the core pages); no tests of the screens' logic yet |
| Integration tests `NCP_IT_*` (SPEC §11.1) | ⬜ | Checked by hand against the local test servers so far |
| `docs/ARCHITECTURE.md`, `docs/TESTING.md` | 🟡 | [TESTING.md](TESTING.md) ✅ (the VM set-up of SPEC §11.2 is not in it); `ARCHITECTURE.md` ⬜ |

## D1 — Browse and view

| Item | Status | Notes |
|---|---|---|
| Sync (initial, incremental, favourites, reconciliation with mass-delete guard) | ✅ | Reconciliation and the mass-delete guard verified on :8089; targeted walk of changed folders (Apple §22.4.2; delete, move, folder removal on :8089) |
| Outbox: optimistic, up to 5 in parallel, ordered per file and per album, back-off, 423 | ✅ | Unit tests; 8 favourites with 5 in flight |
| Photo grid, sections, zoom, rubber band, keyboard, badges, BlurHash placeholders | ✅ | |
| Previews: memory/disk cache, WebP storage (−18.8 %), local thumbnails (libheif, LibRaw) | ✅ / 🟡 | Also for HEIC/RAW in grids when the server has no preview; local video poster frames (AVFoundation on the Mac ✅; FFmpeg on Linux ✅ after a demuxer-thread crash fix; at most 16 MiB of byte ranges per video, none on metered connections) |
| Viewer: progressive loading, zoom, info panel, edited renditions, filmstrip | ✅ | Info panel: rating and flag, camera and exposure, mini map, albums/people/tags opening their pages, Adjust Date…/Set Location… in place; filmstrip (T) shared with the culling view; GNOME window buttons in the window's corner (in the info panel's header when it is open) |
| Video: byte-range streaming, renditions | ✅ | Streaming on Darwin and FFmpeg (Linux); renditions converted, downloaded and played (forced with `NCP_VIDEO_FORCE_RENDITION=1` against :8091) |
| Live Photos | ✅ | Badge, viewer motion, editor Live/Loop/Bounce/Long Exposure (Mac; test data on :8089) |
| Desktop-client synced copies (SPEC §5.6) | ✅ | Real client 4.0.6 on Linux: copies used also while it holds its journal, synced files never uploaded manually or by backup |

## D2 — Albums, sharing, upload, offline

| Item | Status | Notes |
|---|---|---|
| Albums (create, rename, delete, add/remove, cover) | ✅ | |
| `album-covers.json` (covers on servers without `nc:cover`, SPEC §5.7) | ⬜ | |
| `settings.json` (the synced settings keys, SPEC §5.7) | ⬜ | |
| Sharing: collaborators, public link (merge with the server's list) | ✅ | Local server, second user |
| Public album window without an account | ✅ | |
| Deep links `nextcloudphotos://`, web links | 🟡 | Parser ✅; routing via automation; Windows registration in the MSI template only |
| Manual upload (PUT, chunked v2, checksum, never overwrite, folders, into album) | ✅ | 26 MB chunked, collisions, cancel/retry; the queue survives a restart (unit-tested against the in-process server; requests made while signed out are still kept in memory only) |
| Transfers view, header indicator, sidebar summary | ✅ | |
| Drag and drop in/out | 🟡 | Out: local copies directly, Windows virtual files (download on drop), also from the viewers; data unit-tested and checked by automation; real mouse drops not run |
| Offline albums, places, selections; badges; Settings › Storage | ✅ / 🟡 | Downloads wait for an unmetered connection; metered and power-saving paths not exercised |

## D3 — Backup and import

| Item | Status | Notes |
|---|---|---|
| Sources, exclusions, online-only, desktop-client folders | 🟡 | macOS verified; Windows attributes and paths unverified |
| Ledger, 5 dedup layers, first-run summary | ✅ | 33 unit tests; test server: 4 matched, 2 uploaded, 0 duplicates; hash layer (companion) untested |
| Uploads (PUT, chunked resume) | ✅ | One uploader (`net::Uploader`) for manual uploads and backup; chunked resume unit-tested, ≥ 100 MB not run against a server; fixed: a pass no longer starts inside a running pass (double uploads) |
| Folder watching | ✅ / 🟡 | inotify and the poll fallback verified on Linux (watch-limit fallback not run; since 2026-12-06 the folders are listed on a worker thread — the fallback has a test, the inotify part was not run on Linux again); ReadDirectoryChangesW verified on Windows CI (create, rename, delete, subfolders, overflow, root removed); Mac keeps QFileSystemWatcher |
| Conditions: bandwidth limit, metered connections | ✅ / 🟡 | Bandwidth limit for uploads, backup and file downloads (automatic on metered connections); metered and battery paths not exercised on real hardware |
| Backup page, Settings › Backup, "not backed up yet" | ✅ | |
| Device import (cards, cameras, phones) | 🟡 | UDisks2 with a loop-mounted card, polling fallback and gphoto2 import verified on Linux; gphoto2 Directory Browse on the Mac; Windows volume notifications and DCIM detection verified with a VHD on CI; WPD only without a device; no real device |
| Tray, keep running, start at login | ✅ / 🟡 | macOS; Linux XDG autostart, tray via StatusNotifierItem on KWin 6; Windows tray, menu, balloon and start at login on CI |
| Start with the session inside Flatpak (Background portal) | 🔧 | In progress |
| GNOME without a tray: detect the missing StatusNotifierWatcher, explain it in Settings (SPEC §4.4) | ⬜ | GNOME has no tray without the AppIndicator extension |

## D4 — Discover

| Item | Status | Notes |
|---|---|---|
| Search with chips, suggestions, rule-based parser; smart albums | ✅ | Rule builder (All/Any/None, negation, live count); camera and lens conditions over Insights' EXIF; synced through `/.nextcloud-photos/smart-albums.json` with the Apple app (records and tombstones kept; Apple-only conditions kept but match nothing here); ratings filter ✅ |
| Places map (OSM, configurable tiles, clustering, region grids) | ✅ | 50k points in 4–8 ms |
| People (Recognize) | ✅ | Recognize 13.2.1 on :8089: people page, person page, rename |
| Tags (pages, assign/unassign/create via outbox) | ✅ | |
| Folders browser | ✅ | Offline fallback verified |
| Memories, On this day, strip, Save as Album | ✅ | Ported engine with Apple test cases |
| App lock and Archive (PIN; Touch ID / Windows Hello) | 🟡 | PIN seen; Touch ID not triggered; Hello "not available" path on CI (no real Hello); lock on session lock (Windows hook, simulated) |
| Recently deleted | ✅ | |
| Extract text (VW-4: a panel with the server's OCR, Windows OCR) | ⬜ | The server's OCR provider is detected and shown in Settings › Advanced; no panel yet |

## D5 — Edit and tidy

| Item | Status | Notes |
|---|---|---|
| Recipes (versions 1 and 2), storage, sync, conflicts, revert | ✅ | Unit tests + local server; Apple-made recipes shown |
| CPU renderer | ✅ | 79 golden renders from the Apple app (`test_editgolden`): every case mean ΔE ≤ 1.0; 12 cases have a raised max with a reason; auto-enhance informational. Filters and some tones use tables fitted to Apple's output (`EditFittedData.cpp`, decision pending) |
| GPU renderer | ✅ / 🟡 | Editor live preview and viewer (QRhi shader; needs GL 3.3/ES 3); compared with the CPU via Metal (viewer mean ΔE 0.14–0.51) and Linux GL (editor); viewer on Linux GL ✅ (ΔE 0.29); D3D11/WARP editor and scene-graph node ✅ (mean ΔE ≤ 0.04; mask upload bug fixed on all platforms) |
| Editor (Adjust, Crop, Filters) | ✅ | The version-2 tools are listed under R1 below |
| Apply to file, Restore Original, Save as Copy, Image ▸ Rotate | ✅ | |
| HEIC encoding for Save as Copy of HEIC originals (ED-7) | ⬜ | Copies are JPEG (PNG for PNG originals); the Flatpak builds libheif with x265 for it |
| Metadata editing (date, location, batch) (ED-8) | ✅ | Map picker in Adjust Location… (click or drag the pin; tiles only, no place search) |
| Duplicates and Clean up (duplicates, large videos, screenshots, similar shots) | ✅ | |
| Set as desktop background | ✅ / 🟡 | Linux: the GNOME Wallpaper portal set the background for real (asks once); Windows `IDesktopWallpaper` set and read back on CI; Mac dry run only |
| Printing | 🟡 | Print dialog not run |

## D6 — Release

| Item | Status | Notes |
|---|---|---|
| MSI (WiX) and winget manifests | 🟡 | MSI built, installed, upgraded and uninstalled in CI; pre-releases of one version replace each other (`AllowSameVersionUpgrades`); winget multi-file manifests generated per release from the templates in `packaging/windows/winget/`; unsigned until code signing (SPEC §15) |
| Flatpak for Flathub | 🟡 | Built and started in CI by the release workflow; `--device=all`, sound, UDisks2 and removable media (read only) explained in the manifest; screenshots in the metainfo; the git source for Flathub as a commented alternative to the local `dir` source; libheif with x265 for HEIC encoding; submission ⬜ |
| Translations | 🟡 | English source with plurals (`tools/fill-english-plurals.py` after `update_translations`); `.tx/config` with a placeholder project; the Transifex resource and bot ⬜ |
| Accessibility pass | 🟡 | Built-in audit (`a11y-audit`): 0 unnamed/role/keyboard findings on the Mac and in the Linux looks; Orca's AT-SPI tree checked on Linux; Narrator/NVDA not run — [ACCESSIBILITY.md](ACCESSIBILITY.md) |
| Performance pass ([SPEC §10](SPEC.md#10-performance-budgets)) | 🟡 | 100k items: cold start 0.8 s, scrolling without dropped frames (Mac, devel); memory 0.83–1.05 GB Mac footprint (was 1.0–1.17; CPU side ~400 MB, our textures < 70 MB, Metal itself ~170 MB); reference PCs not measured — [PERFORMANCE.md](PERFORMANCE.md) |
| README as a product page with screenshots | 🟡 | Linux screenshots (GNOME, KDE); Windows screenshots ⬜ |
| `docs/RELEASE-CHECKLIST.md` | ✅ | [RELEASE-CHECKLIST.md](RELEASE-CHECKLIST.md); the release workflow writes `SHA256SUMS`, attests provenance and drafts the GitHub release (2026-12-06: written, first run on GitHub ⬜) |

## Implemented ahead of the milestones

Features of the roadmap (SPEC §14) and of the Apple app's later rounds, built before the v1 milestones were done. They
stay (owner, 2026-12-03).

| Item | Roadmap | Status | Notes |
|---|---|---|---|
| Editor tools of recipe version 2: Curves, Color, Masks, Remove brush, Presets shared with the Apple app, batch apply, RAW and Live panels | R1 | ✅ | RAW and Live panels ✅ (real RAW files and Live Photos on :8089; long exposure reads frames through AVFoundation on the Mac); Windows AI masks are a stub (masks "change nothing" there) |
| Not-backed-up photos in the Library timeline with badges, Back Up Now on a selection | R2 | ✅ | Mac |
| Upload dialog for the file-manager integration (account/folder/album, "upload without asking") | R3 | ✅ | Mac: dialog, server folder browser, New Folder, upload into the chosen folder; account switch with two accounts not tried |
| Command line `--upload`, files to the running instance | R3 | ✅ | |
| File-manager integration (.desktop, Dolphin, Nautilus, Explorer, Send to) | R3 | 🟡 | Linux installers verified, app icon and metainfo installed; Windows: Send to and classic verbs (MSI; installed, launched and uninstalled in CI: five launches → one dialog), IExplorerCommand and share target (MSIX manifest checked); Explorer and the share sheet not run by a person |
| Local viewer as default image viewer | R3 | ✅ / 🟡 | Live pairs, lossless JPEG rotate (a rotated copy in desktop-client sync folders, SPEC §5.6), Show in Library, no sync before the first picture — seen on macOS; Windows/Linux not run |
| Notifications (notify_push / polling) | R3 | ✅ / 🟡 | Polling with the Notifications app on :8089, activation opens the page; GNOME Shell shows them; notify_push not run |
| KRunner / GNOME search providers | R3 | ✅ | Called with gdbus on Linux: results and activation verified |
| Package builds: MSIX (unsigned), portable zip, AppImage (zsync) | R4 | 🟡 | Built and started in CI by the release workflow; Store submission ⬜ |
| Updater (MSI and AppImage; signed feed or GitHub releases) | R4, SPEC §2 | ✅ / 🟡 | MSI self-upgrade from a local feed verified on CI (per-user); no Nextcloud feed/key/release yet |
| CI (GitHub Actions) | R5 | ✅ | `build.yml`, `release.yml`; third-party actions in `build.yml` pinned to commits |
| Culling (ratings, flags, culling view, loupe, focus/clipping overlays, compare) | R6 | ✅ | Ratings are the Apple app's tags (`★`…`★★★★★`, `Pick`, `Rejected`); rating keys in the import window not tried |
| External editors ("Edit in…") | R6 | 🟡 | Save-and-upload path tested; a real third-party editor not launched; Windows/Linux editor discovery unverified |
| Memory films (plan, Ken Burns, styles, synthesised scores, player) | R7 | ✅ | Mac against :8089 incl. inline video, Live shots and map flights (fixed: an unlocated video between stops dropped the flight) |
| Export as video (MP4 H.264/HEVC + AAC, 1080p/720p) | R7 | ✅ / 🟡 | Mac via AVAssetWriter incl. video and Live clips; Linux via Qt's FFmpeg backend (YUV 4:2:0 H.264/HEVC + AAC, ffprobe checked), also Then and Now; Windows FFmpeg H.264 + AAC on CI |
| Year in Review (cards, film, card video, PNGs) | R7 | ✅ | Pet/snow/beach cards need labels |
| Through the years | R7 | ✅ | With Recognize's face boxes on :8089 |
| Own music (cut to its beat), videos' sound in exports, start paused with a screen reader | R7 | ✅ | Mac; Windows screen-reader flag verified on CI |
| Rename… with patterns, location from a photo (batch fixes) | R8 | ✅ | |
| Folder rules (date folders, albums; lease shared with the Apple app, log) | R8 | ✅ | Mac against :8089 |
| GPX/KML geotagging (clock offset, preview map, undo) | R8 | ✅ | Mac against :8089 |
| Import Library… (Google Takeout, iCloud Photos exports, folders; ZIP parts read in place) | R9 | 🟡 | Mac against :8089 with a fake Takeout; iCloud only in unit tests; three uploads at a time (24 photos 7.0 → 5.3 s) |
| Family library (suggestions, move/copy) | R12 | ✅ | Day/place and members rules, copy and move verified |
| Smart offline (Apple's policy, 1/5/20 GB, previews or originals) | — | ✅ | Default Small 1 GB like the Apple app; verified on :8089 |
| Free up space | — | ✅ | Mac, to the trash, server re-checked per file |
| Command palette | — | ✅ | |
| Similar photos, Insights | — | ✅ | |
| Photo of the day | — | ✅ | |
| Wallpaper and lock-screen shuffle | — | 🟡 | Mac dry run only; Linux: the GNOME Wallpaper portal; Windows `IDesktopWallpaper` and LockScreen (also unpackaged) set and read back on CI |
| Photo frame (keeps the display awake) | — | ✅ | Mac; Linux Inhibit (ScreenSaver and portal) |
| Windows screensaver (`NextcloudPhotos.scr`) | — | ✅ | `/s`, `/p`, `/c` on CI; shipped in MSI/MSIX; "Use as Screen Saver…" in Settings |
| Add from phone (QR, upload-only link, one hour) | — | ✅ | :8089 |
| Colour from the photo, living covers | — | ✅ | No Live Photo or depth covers |
| Guest mode | — | ✅ | PIN path; system authentication not triggered |
| Collages and cards | — | ✅ / 🟡 | JPEG/PNG and print-size PDF, Save to Nextcloud, Create Card from memories, Create Collage from albums; Print dialog not run |
| Postcards (send as link with note, e-mail, save) | — | 🟡 | Send verified on :8089; Linux e-mail portal run with the mailto fallback; Windows/Mac use mailto |
| Stickers (book in the Apple format, manual cut-out, clipboard, person packs) | — | ✅ / 🟡 | Mac; person packs start from a head-and-shoulders outline; Windows AI cut-out is a stub |
| Then and now (spots, compare, time-lapse, video export) | — | ✅ / 🟡 | "Same view" by greyscale signatures (no ML); MP4 export verified on the Mac and Linux (FFmpeg) |
| Travel globe and countries | — | 🟡 | Qt Quick 3D globe (also on Linux/llvmpipe) with a flat-map fallback; countries via an opt-in Nominatim lookup (the test server has no country codes) |
| Weekly prompts | — | ✅ / 🟡 | Album add and Linux notification verified; reminder only while the app runs |
| Motion (Apple §17; one Reduce Motion source) | — | 🟡 | Built (viewer zoom from the tile, page transitions, hovers per platform); checked by state, never watched on screen; Windows not seen |
| Importance-aware cache (Apple §18) | — | ✅ | Importance tiers and size pools, trim off the main thread (200k files 7.9 s), memory-pressure relief, Settings › Storage limit; unit tests |
| Editable sidebar (Apple §19) | — | ✅ | Pin, hide, reorder (Move Up/Down and drag; drag tested through automation, no real mouse), per account; Mac and GNOME |

## Open v1 items

- **D0:** the `Brand` type; `docs/ARCHITECTURE.md`; QML tests; the `NCP_IT_*` integration tests.
- **D2:** `album-covers.json` and `settings.json` (SPEC §5.7).
- **D3:** start with the session inside Flatpak through the Background portal (🔧 in progress); GNOME without a tray:
  the detection and the explanation in Settings.
- **D4:** Extract text (the panel with the server's OCR, and Windows OCR).
- **D5:** HEIC encoding for Save as Copy.
- **D6:** the Mica backdrop; code signing, the winget and Flathub submissions, the Transifex resource (SPEC §15);
  Windows screenshots; Narrator/NVDA; the reference-PC measurements.

## Known small issues

- (The selected Map segment's text in the Windows look is fixed: it was white on the white pill. The elided "Curves"
  tab is probably fixed by the shared editor tab widths; not seen.)
- Right-to-left: the sidebar mirrors; the memories strip's edge fade and the photo grid's order do not yet.
- Server limits: Photos drops dates before 1970 (shows the upload date); no server EXIF for RAW/HEIC (Insights misses RAW cameras); `.cr3` has no MIME type. Written up as issues to file in [UPSTREAM.md](UPSTREAM.md).
- Fixed in round 4: PhotoGrid width binding loop, Travel dialog loop, KDE Undo/Redo dimming, batch-preset button order, GNOME Then and Now icon, Live badge on bright photos, RAW panel wording.
- Fixed in round 2: Highlights slider position, `selectionAllFavorite`, the delete dialog's binding loop, pages left
  alive after navigation (dialogs stayed on screen).

## Decisions made while building

Recorded in the archived spec of 2026-11-27 ([archive/SPEC-2026-11-27.md](archive/SPEC-2026-11-27.md)) and still valid:

- Archived §3.1: no QCoro; blocking calls on worker threads.
- Archived §6.2: platform chrome by `Theme.desktop` instead of QML file selectors.
- SPEC §2 "Data paths" (archived §4.2): the data folder is `nextcloud-photos`, never the desktop client's `Nextcloud`
  folder.
- Schema migrations: 2 backup ledger, 3 offline selections, 4 edit recipes, 5 smart albums, 6 culling marks, 7 organize (smart album rules, folder rules, import journal), 8 family decisions, 9 camera make/model, 10 cache importance, 11 targeted sync walk and smart offline.
