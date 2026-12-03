# Section map: spec of 2026-11-27 → SPEC.md

Code comments written before 2026-12-03 cite "SPEC §n" with the numbering of the spec of 2026-11-27
([SPEC-2026-11-27.md](SPEC-2026-11-27.md)). That spec described few features itself: for most of them it pointed to the
Apple app's spec (its §5.3–§5.5 "as Apple §5.4", its §7.1 parity map "Same"). So the code also cites Apple section
numbers as "SPEC §n" where the old spec had no such section (for example "SPEC §7.19" for Apple §7.19 Offline, or
"SPEC §16.4" for Apple §16.4 Organising). This table maps both kinds to the current [SPEC.md](../SPEC.md).

`scripts/renumber-spec-refs.py` reads this table and rewrites the references (dry run by default, `--apply` to write).
**Run it once**, after the branches written against the old numbering are merged: the rewritten references use the new
numbers and would be mapped again by a second run.

The **New** column is one of:

- `§n` — the section of SPEC.md that now holds the requirement; the reference stays "SPEC §n".
- `archive` — no counterpart in SPEC.md (the details exist only in the old spec); the reference becomes
  "SPEC-2026-11-27 §n" and keeps the old number.
- `Apple` — a section of the Apple app's spec (`docs/reference/apple-app/SPEC.md`) cited as "SPEC"; the reference
  becomes "Apple §n" with the same number. A row ending in `.*` covers every subsection.

References after "row" or "rows" (as in "SPEC §7.1 rows §15.2, §15.5") name rows of the old parity map by their Apple
section and are kept as they are. A range ("§8.1–§8.4") whose ends do not map to an ordered range of SPEC.md becomes an
archive reference.

| Old § | Old title (2026-11-27), or what the code meant | New | Note |
|---|---|---|---|
| §0 | Documents in this folder | §0 | |
| §1 | Product | §1 | |
| §1.1 | Goal | §1.1 | |
| §1.2 | Target users | §1.2 | |
| §1.3 | Non-goals | §1.3 | |
| §2 | Decisions | §2 | |
| §3 | Platforms and technology | §3 | |
| §3.1 | Toolchain | §3.1 | |
| §3.2 | Libraries | §3.2 | |
| §3.3 | Operating-system APIs | §3.2 | The C++/WinRT and Windows SDK row |
| §4 | Architecture | §4 | |
| §4.1 | Repository layout | §4.1 | |
| §4.2 | Identifiers | §2 | Rows "App id" and "Data paths" |
| §4.3 | Layers | §4.2 | |
| §4.3.1 | Layers: networking | §4.2 | |
| §4.3.2 | Layers: store | §4.2 | |
| §4.3.3 | Layers: observed queries | §4.3 | View models fed from the store's change notifications |
| §4.3.4 | Layers: sync engine | §5.4 | |
| §4.3.5 | Layers: outbox | §4.2 | Item 4, Outbox |
| §4.3.6 | Layers: media pipeline | §5.5 | |
| §4.3.7 | Layers: feature model | §4.2 | |
| §4.3.8 | Layers: platform layer | §4.1 | `platform/` |
| §4.4 | Processes, threads and background operation | §4.4 | Threads: §4.3 |
| §4.5 | Logging and diagnostics | §4.5 | |
| §4.6 | Media pipeline | §5.5 | |
| §4.7 | Settings storage | §4.7 | |
| §4.8 | Deep links and command line | §4.8 | |
| §4.9 | Branding | §4.9 | |
| §5 | Server integration | §5 | |
| §5.1 | Login and accounts | §5.1 | |
| §5.1.1 | Login: Login Flow v2 | §5.1.1 | |
| §5.1.2 | Login: desktop-client accounts, login links | §5.1.2 | Desktop-client accounts: §5.1.3 |
| §5.1.3 | Login: app password in the keychain | §8.1 | |
| §5.1.4 | Login: certificates | §5.1.4 | |
| §5.1.5 | Login: several accounts | §5.1.5 | |
| §5.1.6 | Login: 401, remote wipe | §5.1.6 | |
| §5.1.7 | Login: logout (Apple §5.1.7) | §5.1.7 | Remove account |
| §5.1.8 | Login: policies | §5.1.9 | Managed setups |
| §5.2 | Feature detection | §5.3 | |
| §5.3 | Index and sync | §5.4 | |
| §5.4 | Previews, originals, video | §5.5 | |
| §5.4.1 | (Apple §5.4.1) What is indexed | §5.4.1 | |
| §5.4.2 | (Apple §5.4.2) Schema | §5.4.2 | |
| §5.4.3 | (Apple §5.4.3) Initial sync | §5.4.3 | |
| §5.4.4 | (Apple §5.4.4) Incremental sync | §5.4.3 | |
| §5.4.5 | (Apple §5.4.5) Conflicts | §5.4.4 | |
| §5.5 | Notifications without a push proxy | archive | notify_push: implemented ahead, SPEC §14 |
| §5.5.1 | (Apple §5.5.1) Previews | §5.5 | |
| §5.6 | The Nextcloud desktop sync client | §5.6 | |
| §6 | User experience | §6 | |
| §6.1 | Principles | §6.1 | |
| §6.2 | Platform looks | §6.3 | |
| §6.3 | Information architecture | §6.2 | Window layout |
| §6.4 | Commands and shortcuts | §6.7 | |
| §6.5 | Photo grid | §6.4 | |
| §6.6 | Map | §7.8 | |
| §6.7 | Empty, loading and error states | §6.6 | |
| §7 | Features | §7 | |
| §7.1 | Parity map | archive | |
| §7.2 | Apple-only features: what replaces them | archive | |
| §7.3 | Editing parity | §7.15 | |
| §7.4 | (Apple §7.4) Info panel | §7.4 | |
| §7.5 | (Apple §7.5) Albums | §7.5 | |
| §7.6 | (Apple §7.6) Sharing | §7.6 | |
| §7.7 | (Apple §7.7) Search, filters, smart albums | §7.7 | |
| §7.8 | (Apple §7.8) Places and map | §7.8 | |
| §7.9 | (Apple §7.9) People | §7.9 | |
| §7.10 | (Apple §7.10) Tags | §7.10 | |
| §7.11 | (Apple §7.11) Folders and Shared with you | §7.11 | |
| §7.12 | (Apple §7.12) Memories and On this day | §7.12 | |
| §7.13 | (Apple §7.13) Archive | §7.13 | |
| §7.14 | (Apple §7.14) Recently deleted | §7.14 | |
| §7.15 | (Apple §7.15) Duplicates and free up space | §7.21 | |
| §7.16 | (Apple §7.16) Editing | §7.15 | |
| §7.17 | (Apple §7.17) Manual upload | §7.16 | |
| §7.18 | (Apple §7.18) Backup | §7.17 | |
| §7.19 | (Apple §7.19) Offline | §7.19 | |
| §7.20 | (Apple §7.20) Smart features | Apple | |
| §7.21 | (Apple §7.21) Notifications | Apple | |
| §7.22 | (Apple §7.22) Widgets | Apple | |
| §7.23 | (Apple §7.23) App Intents, Spotlight | Apple | |
| §7.24 | (Apple §7.24) Share extension, drag and drop, export | §7.20 | |
| §7.25 | (Apple §7.25) Settings | §7.22 | |
| §8 | Desktop features | archive | |
| §8.1 | Backup | §7.17 | |
| §8.1.1 | Backup: sources | §7.17.1 | |
| §8.1.2 | Backup: options | §7.17.2 | |
| §8.1.3 | Backup: ledger | §7.17.3 | |
| §8.1.4 | Backup: duplicate protection | §7.17.4 | |
| §8.1.5 | Backup you can see | §7.17.5 | Local photos in the Library: SPEC §14 R2 |
| §8.1.6 | Free up space | archive | Implemented ahead, SPEC §14 |
| §8.2 | Import from cameras, memory cards and phones | §7.18 | |
| §8.3 | Tray and background operation | §4.4 | |
| §8.4 | File manager integration and "Send to" | archive | SPEC §14 R3 |
| §8.5 | Default image viewer | archive | SPEC §14 R3 |
| §8.6 | Notifications, sharing and desktop search | archive | SPEC §14 R3 |
| §8.7 | Drag and drop | §6.4 | |
| §8.8 | Wallpaper, lock screen, screensaver, photo frame | archive | Implemented ahead, SPEC §14 |
| §8.9 | Add from phone | archive | Implemented ahead, SPEC §14 |
| §8.10 | Updates | §2 | Row "Updates" |
| §9 | On-device intelligence | archive | The AI rule: SPEC §2 |
| §10 | Security and privacy | §8 | |
| §11 | Accessibility and localisation | §9 | |
| §12 | Performance budgets | §10 | |
| §13 | Testing | §11 | |
| §14 | Packaging | §13.7 | |
| §15 | Engineering conventions | §12 | |
| §15.* | (Apple §15.n) Delight: films, photographer, ambient, imports, extras | Apple | |
| §16 | Milestones | §13 | |
| §16.* | (Apple §16.n) Elegant and powerful | Apple | |
| §17 | Prerequisites and open items | §15 | |
| §17.* | (Apple §17.n) Motion and glass | Apple | |
| §18.* | (Apple §18.n) Caching | Apple | |
| §19.* | (Apple §19.n) Sidebar and toolbars | Apple | |
| §20.* | (Apple §20.n) Stabilisation | Apple | |
| §21.* | (Apple §21.n) Further features | Apple | |
| §22.* | (Apple §22.n) M13 | Apple | |

The script also rewrites paths of the reference docs that moved on 2026-12-03:

| Old path | New path |
|---|---|
| `docs/reference/photos-server-api.md` | `docs/reference/server/photos-server-api.md` |
| `docs/reference/photos-extended-api.md` | `docs/reference/server/photos-extended-api.md` |
| `docs/reference/nextcloud-ios-and-nextcloudkit.md` | `docs/reference/apple-app/nextcloud-ios-and-nextcloudkit.md` |
| `docs/reference/apple/` | `docs/reference/apple-app/` |
