# Status

What is built and how it was verified, against [SPEC.md](SPEC.md). Updated with every change that moves a status.

Legend: ✅ built and verified (how is said) · 🟡 built, not fully verified · ⬜ not built yet.

Last update: 2026-11-28 (round 1 merged; round 2: photographer, capture and Linux polish merged).

## Platforms

| Platform | Build | Tests | Run |
|---|---|---|---|
| macOS 27 (dev) | ✅ Homebrew Qt 6.12 | ✅ 28/28 suites | ✅ against the local test server (all pages below seen via the automation hook) |
| Linux | ✅ devel server, Ubuntu 26.04, Qt 6.10.2, GCC 15, no warnings | ✅ 22/22 suites (before the capture merge) | ✅ under Xvfb: every round-1 page and dialog in the GNOME (light/dark) and KDE looks; real Wayland/Plasma sessions not run |
| Windows 11 | 🟡 CI (MSVC 2022, Qt 6.10.1): the D0/D1 code built; the merged round 1 not yet through CI | 🟡 | ⬜ never run (CI only, owner's choice); a runnable zip is uploaded by CI once green |

## D0 — Foundation

| Item | Status | Notes |
|---|---|---|
| Repo, CMake, licences, REUSE, CI (Linux/Windows/macOS + REUSE) | ✅ | Warnings not yet errors in CI |
| Networking, DAV/OCS, Photos API, initial-state scraper, feature detection | ✅ | Unit tests + local servers |
| Login Flow v2 in the browser, pasted links, desktop-client accounts, certificates | 🟡 | Debug login verified; browser flow and certificate dialog not run |
| Accounts (add, switch, remove with revocation, remote wipe) | 🟡 | Remove/wipe not exercised |
| Secrets in the keychain (QtKeychain) | 🟡 | Mac debug builds use a file store |
| Store, migrations (v6), change notifications | ✅ | Unit tests incl. 100k items |
| Diagnostics: redacted rotating log, export | ✅ | Mac |
| Policies (registry / policy.json) | 🟡 | JSON verified, registry unverified |
| Platform looks, menus, icons | ✅ / 🟡 | macOS ✅; Linux ✅ under Xvfb: GNOME header bar with client-side decorations (button layout from GNOME's setting, rounded corners), libadwaita-style controls (`Nextcloud.Photos.Adwaita` on top of Fusion), KDE Show Menubar (Ctrl+M), theme icons checked against Adwaita 50 / Breeze 6; Windows look not seen |
| Translations (English plurals; Transifex resource ⬜) | 🟡 | `tools/fill-english-plurals.py` after `update_translations` |

## D1 — Browse and view

| Item | Status | Notes |
|---|---|---|
| Sync (initial, incremental, favourites, reconciliation with mass-delete guard) | ✅ / 🟡 | Reconciliation against deletes not exercised; targeted walk ⬜ |
| Outbox: optimistic, up to 5 in parallel, ordered per file and per album, back-off, 423 | ✅ | Unit tests; 8 favourites with 5 in flight |
| Photo grid, sections, zoom, rubber band, keyboard, badges, BlurHash placeholders | ✅ | |
| Previews: memory/disk cache, WebP storage (−18.8 %), local thumbnails (libheif, LibRaw) | ✅ | |
| Viewer: progressive loading, zoom, info, edited renditions | ✅ | |
| Video: byte-range streaming, renditions | 🟡 | Streaming seen (Darwin backend); FFmpeg backend and renditions unverified |
| Live Photos | 🟡 | Not verified with a Live Photo |
| Desktop-client synced copies (§5.6) | 🟡 | Unit tests with a fixture journal; no real client |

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
| Drag and drop in/out | 🟡 | Needs real mouse events; Windows virtual files ⬜ |
| Command line `--upload`, files to the running instance | ✅ | |
| File-manager integration (.desktop, Dolphin, Nautilus) | 🟡 | Linux installers verified, app icon and metainfo installed; Windows Send to / Explorer command / share target ⬜ |
| Local viewer as default image viewer | ✅ / 🟡 | Seen on macOS; Live pairs, rotate, "Show in Library", no-sync-first ⬜ |
| Offline albums, places, selections; badges; Settings › Storage | ✅ | Smart offline scoring and metered check ⬜ |

## D3 — Backup and device import

| Item | Status | Notes |
|---|---|---|
| Sources, exclusions, online-only, desktop-client folders | 🟡 | macOS verified; Windows attributes and paths unverified |
| Ledger, 5 dedup layers, first-run summary | ✅ | 33 unit tests; test server: 4 matched, 2 uploaded, 0 duplicates; hash layer (companion) untested |
| Uploads (PUT, chunked resume) | ✅ | One uploader (`net::Uploader`) for manual uploads and backup; chunked resume unit-tested, ≥ 100 MB not run against a server; fixed: a pass no longer starts inside a running pass (double uploads) |
| Folder watching | 🟡 | inotify (Linux) and ReadDirectoryChangesW (Windows) built, not yet run; Mac keeps QFileSystemWatcher |
| Backup page, Settings › Backup, "not backed up yet" | ✅ | Not-backed-up photos in the Library timeline with badges, Back Up Now on a selection (Mac) |
| Device import (cards, cameras, phones) | 🟡 | Cards simulated; MTP/PTP via libgphoto2 verified with its Directory Browse camera on the Mac; WPD, UDisks2 and Windows notifications unverified; no real device |
| Tray, keep running, start at login | 🟡 | macOS verified; Linux XDG autostart ✅, tray not shown under Xvfb (no StatusNotifierWatcher); Windows unverified |
| Free up space, bandwidth limit, back up a selection | ✅ / ⬜ | Free up space ✅ (Mac, to the trash, server re-checked per file); back up a selection ✅; bandwidth limit ⬜ |

## D4 — Discover

| Item | Status | Notes |
|---|---|---|
| Places map (OSM, configurable tiles, clustering, region grids) | ✅ | 50k points in 4–8 ms |
| People (Recognize) | 🟡 | No Recognize on the test servers |
| Tags (pages, assign/unassign/create via outbox) | ✅ | |
| Folders browser | ✅ / 🟡 | Offline fallback not exercised |
| Memories, On this day, strip, Save as Album | ✅ | Ported engine with Apple test cases |
| Search with chips, suggestions, rule-based parser; smart albums on this device | ✅ | Server `smartAlbums` sync ⬜; ratings filter ✅ |
| Command palette | ✅ | |
| App lock and Archive (PIN; Touch ID / Windows Hello) | 🟡 | PIN seen; Touch ID not triggered; Hello unverified |
| Notifications (notify_push / polling) | 🟡 | Unit tests; Linux: freedesktop Notify call seen on the bus, tray balloon fallback; no notifications app on the test servers |
| KRunner / GNOME search providers | ✅ | Called with gdbus on Linux: results and activation verified |

## D5 — Editing

| Item | Status | Notes |
|---|---|---|
| Recipes v1/v2, storage, sync, conflicts, revert | ✅ | Unit tests + local server; Apple-made recipes shown |
| CPU renderer | 🟡 | Formulas unit-tested; golden renders from the Apple app ⬜ |
| GPU renderer | ⬜ | |
| Editor (Adjust, Crop, Filters, Curves, Color, history, before/after, copy/paste) | ✅ | Masks panel, Remove-objects brush, RAW/Live panels, presets, batch ⬜ |
| Apply to file, Restore Original, Save as Copy, Image ▸ Rotate | ✅ | |
| External editors ("Edit in…") | 🟡 | Save-and-upload path tested; a real third-party editor not launched; Windows/Linux editor discovery unverified |

## D6 — Advanced

| Item | Status | Notes |
|---|---|---|
| Recently deleted | ✅ | |
| Metadata editing (date, location, batch) | ✅ | No map picker |
| Clean up (duplicates, large videos, screenshots, similar shots) | ✅ | |
| Culling (ratings, flags, culling view, loupe, focus/clipping overlays, compare) | ✅ | Ratings are the Apple app's tags (`★`…`★★★★★`, `Pick`, `Rejected`); rating keys in the import window not tried |
| Similar photos, Insights | ✅ | |
| Imports (Takeout, iCloud), folder rules, GPX | ⬜ | In progress (round 2) |

## D7–D9

Not started: memory films and export, Year in Review film, through the years, film styles, then and now, travel globe,
collages and cards, stickers, photo of the day, wallpaper and lock-screen shuffle, photo frame, Windows screensaver,
postcards, family library, weekly prompts, add from phone, colour from the photo, living covers, guest mode (D7);
motion polish, importance-aware cache in full, editable sidebar, accessibility audit, performance on the reference PCs,
updater, package builds and store submissions (D8).

## Known small issues

- Binding-loop warnings: PhotoGrid width on Folders/Person pages (seen on the Mac, not reproduced on Linux).
- Windows look on the Mac: the selected Map segment's text looks dimmed. (The elided "Curves" tab is probably fixed by
  the shared editor tab widths; not seen.)
- Fixed in round 2: Highlights slider position, `selectionAllFavorite`, the delete dialog's binding loop, pages left
  alive after navigation (dialogs stayed on screen).

## Decisions made while building (already in SPEC.md)

- §3.1: no QCoro; blocking calls on worker threads.
- §6.2: platform chrome by `Theme.desktop` instead of QML file selectors.
- §4.2: data folder `nextcloud-photos`, never the desktop client's `Nextcloud` folder.
- Schema migrations: 2 backup ledger, 3 offline selections, 4 edit recipes, 5 smart albums, 6 culling marks.
