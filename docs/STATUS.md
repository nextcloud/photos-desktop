# Status

What is built and how it was verified, against [SPEC.md](SPEC.md). Updated with every change that moves a status.

Legend: ✅ built and verified (how is said) · 🟡 built, not fully verified · ⬜ not built yet.

Last update: 2026-11-28 (D0/D1 foundation).

## Platforms

| Platform | Build | Run | Notes |
|---|---|---|---|
| macOS 27 (dev) | ✅ local (Homebrew Qt 6.12) | ✅ logged in to the local test server (504-item library, 458 visible), screenshots via the automation hook | Development only (§2) |
| Linux | 🟡 CI workflow (Ubuntu 24.04, Qt 6.10.1) | ⬜ | Next: build and screenshots on the devel server (Ubuntu 26.04, Qt 6.10.2), KDE and GNOME looks |
| Windows 11 | 🟡 CI workflow (MSVC 2022, Qt 6.10.1) | ⬜ | Verified by CI only (owner's decision); needs the GitHub repo |

## D0 — Foundation

| Item | Status | Notes |
|---|---|---|
| Repo, CMake, licences (GPL-2.0-or-later), REUSE.toml | ✅ | REUSE lint runs in CI |
| CI (Linux, Windows, macOS builds + unit tests, REUSE) | 🟡 | `.github/workflows/build.yml`; first run with the GitHub repo. Warnings are not errors yet. |
| Model (`src/model`) | ✅ | Unit tests |
| Networking: HTTP client with own certificate trust, DAV bodies/parser, OCS, Photos API, initial-state scraper | ✅ | Unit tests (golden bodies, multistatus fixture) and against the local server |
| Login Flow v2 in the browser, pasted `nc://login` links, one-time links, desktop-client accounts, untrusted certificates | 🟡 | Debug login verified against the local server; browser flow and certificate dialog not run yet |
| Accounts: add, switch, remove (revocation), remote wipe check | 🟡 | Built; remove/wipe not exercised |
| Secrets in the OS keychain (QtKeychain) | 🟡 | Debug macOS builds use the development file store (as the Apple app) |
| Feature detection (capabilities, config API / initial state, probes) | ✅ | Ran against the local extended server |
| Store: SQLite wrapper, schema, change notifications (observed queries) | ✅ | Unit tests incl. 100 000-item timeline query (42 ms on an M-series Mac, Debug) |
| Logging, redacted log file, diagnostics export | ⬜ | Qt logging categories only |
| Policies (registry / policy.json) | ⬜ | |
| Single instance, command line, automation hook | ✅ | Used for all screenshots |
| Platform looks: FluentWinUI3 / Breeze / Adwaita palette / macOS style, menu bar on KDE+Mac, primary menu on GNOME, More menu on Windows, platform icons (Segoe Fluent glyphs, icon themes, bundled set) | 🟡 | macOS look seen; the others need the Linux/Windows runs. GNOME uses Fusion with an Adwaita palette (own Adwaita style ⬜), no client-side header bar yet |
| Translations (Qt .ts, English plurals, Transifex) | 🟡 | `i18n/photos_en.ts` (plurals); Transifex resource ⬜ (§17) |

## D1 — Browse and view

| Item | Status | Notes |
|---|---|---|
| Initial sync (keyset paging, boundary second), incremental sync (root ETags, delta SEARCH, late metadata), favourites check | ✅ | 458 items synced from the local server |
| Reconciliation (resumable walk, mass-delete guard with suspects) | 🟡 | Built; not exercised against deletes yet. Targeted (folder-tree) walk ⬜ |
| Outbox (optimistic writes, per-file order, back-off, 412/404 by file id, 423) | 🟡 | Unit test for the optimistic part; runs sequentially (spec: up to 5 in parallel ⬜) |
| Photo grid (scene graph, sections, zoom levels, rubber band, keyboard, platform click behaviour, badges) | ✅ | Seen on macOS with the test library |
| Sticky month, year scrubber, empty states | 🟡 | |
| Previews: memory + disk cache, buckets, local thumbnails from originals (libheif, LibRaw), trimming | ✅ | Seen; WebP storage of previews ⬜ (server bytes are stored as they come) |
| BlurHash placeholders in the grid | ⬜ | Decoder built; the grid shows a neutral placeholder |
| Viewer: progressive loading, zoom/pan, wheel/keys, info panel | ✅ | Seen on macOS |
| Video playback | 🟡 | Plays from the downloaded original; byte-range streaming ⬜ |
| Live Photos | 🟡 | Plays the motion part on demand; not verified with a Live Photo |
| Favourite, delete, archive, export, open in browser, copy link | 🟡 | Built; export/delete not exercised |
| Albums (list, content, create, rename, delete, add/remove, cover), places | 🟡 | Albums list/content seen; writes not exercised |
| Desktop-client synced copies (§5.6) | ⬜ | |
| Settings window (account, library, storage, server features) | 🟡 | |

## D2–D9

Not started: manual upload, sharing, offline albums, drag & drop, file-manager integration, default image viewer (D2);
backup and device import, tray (D3); map, people, tags, folders, memories, search UI beyond the index, smart albums,
app lock, notifications, search providers (D4); editing with recipes (D5); D6–D9.

## Decisions made while building (already in SPEC.md)

- §3.1: no QCoro; blocking calls on worker threads.
- §6.2: platform chrome by `Theme.desktop` instead of QML file selectors.
- §4.2: data folder `nextcloud-photos`, never the desktop client's `Nextcloud` folder (on this Mac a stale symlink of
  the desktop client sat there and made the database fail to open).
