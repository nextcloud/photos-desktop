<p align="center">
  <img src="resources/icons/app-icon-256.png" width="112" height="112" alt="The Nextcloud Photos app icon: a white mountain and sun on a blue rounded square">
</p>

<h1 align="center">Nextcloud Photos for Windows and Linux</h1>

<p align="center">
  <b>Every photo and video you own, on the Nextcloud you trust — in a fast, native app for your PC.</b><br>
  Windows 11 · KDE Plasma · GNOME
</p>

<p align="center">
  <a href="https://github.com/nextcloud/photos-desktop/actions/workflows/build.yml"><img src="https://github.com/nextcloud/photos-desktop/actions/workflows/build.yml/badge.svg?branch=main" alt="Build status"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/licence-GPL--2.0--or--later-blue" alt="Licence: GPL-2.0-or-later"></a>
  <img src="https://img.shields.io/badge/status-alpha-orange" alt="Status: alpha">
  <img src="https://img.shields.io/badge/Qt-6.10%2B-41cd52" alt="Qt 6.10 or later">
</p>

<p align="center">
  <img src="docs/screenshots/clip-library.webp" width="900" alt="A screen recording of the Library on GNOME: scrolling through January 2025 in Lisbon, November 2024 in Amsterdam and October 2024 in Seoul and Tokyo, then zooming out until every year of photos fits on one screen">
</p>

Nextcloud Photos brings your Nextcloud photo library to the desktop: **a library that opens instantly**, **memories
that turn into films**, **a map and a 3D globe of everywhere you have been**, **an editor that never touches your
original**, and **backup for every folder, memory card, camera and phone** you plug in. It works with the Photos app
that already runs on your Nextcloud, needs no changes on your server, and looks like it belongs on Windows 11, KDE
Plasma and GNOME.

> **Status: alpha.** Most of the app is built and used every day during development on Linux and macOS. On Windows it
> is built, installed and tested automatically on a Windows desktop in CI, but nobody has used it on a real PC yet.
> What works, how it was checked and what is still missing: [docs/STATUS.md](docs/STATUS.md).

## Highlights

<table>
  <tr>
    <td width="33%" valign="top"><b>⚡ Instant</b><br>The library is indexed on your PC: it opens and scrolls without waiting for the server, also offline. 100,000 photos start in under a second on our development machines.</td>
    <td width="33%" valign="top"><b>🎞️ Memories as films</b><br>On this day, trips and years become films with music, slow pans and map flights — and export as MP4.</td>
    <td width="33%" valign="top"><b>🌍 Everywhere you've been</b><br>A map of your photos, a 3D travel globe, and <i>Then and Now</i> for the places you photographed years apart.</td>
  </tr>
  <tr>
    <td valign="top"><b>🎨 Edits that never touch the original</b><br>Light, colour, curves, presets and more — saved as a recipe the Apple app shares, never written into the photo.</td>
    <td valign="top"><b>💾 Backup for everything</b><br>Watched folders, memory cards, cameras, phones and Google Takeout or iCloud exports — and nothing uploaded twice.</td>
    <td valign="top"><b>🔒 Yours</b><br>No analytics, no ads, no AI models of our own. Your photos stay on your Nextcloud.</td>
  </tr>
</table>

## Your whole library, instantly

Zoom from big tiles to days, months and years with Ctrl and the mouse wheel, a touchpad pinch or Ctrl + plus and
minus; select with a rubber band, Ctrl- and Shift-click or the keyboard. HEIC and RAW photos get thumbnails made on the
PC when the server has none, videos stream as you watch them, and Live Photos play their motion in the viewer
([docs/PERFORMANCE.md](docs/PERFORMANCE.md)).

The viewer puts the photo first: the next and previous photo with the arrow keys, zoom, full screen (F11) and an info
panel with the date, place, camera, file and folder. F5 plays an album or a memory as a slideshow.

<p align="center">
  <img src="docs/screenshots/clip-viewer.webp" width="860" alt="A screen recording of the viewer: photos of Lisbon one after the other – a church, a curved façade, a wall with a carved face, a yellow church on a busy square, the Carmo convent – then the info panel with the date, the place on a small map, the camera and the folder">
</p>

<table>
  <tr>
    <td><img src="docs/screenshots/linux-kde-library.jpg" width="420" alt="The Library on KDE Plasma: Breeze controls and icons, a menu bar with File, Edit, Image, View, Go, Settings and Help, and the photos grouped by month"></td>
    <td><img src="docs/screenshots/linux-gnome-dark-years.jpg" width="420" alt="The Library on GNOME in dark mode, zoomed out to years: 2025, 2024, 2023, 2022 and earlier, each with all its photos as small tiles"></td>
  </tr>
  <tr>
    <td align="center">KDE Plasma: Breeze and a menu bar</td>
    <td align="center">GNOME, dark, zoomed out to years</td>
  </tr>
</table>

## Memories that become films

On this day, your trips and your years come together as memories. Play one and it becomes a film: a title card, slow
moves across each photo, cross-fades, video clips and Live Photos, and map flights between the stops of a trip. Pick a
style and music — or your own song, cut to its beat — and export the film as an MP4 video. **Year in Review** turns
each year into cards and a film, **Through the Years** follows one person across the years, and a **Photo of the Day**
waits on the Memories page.

<p align="center">
  <img src="docs/screenshots/clip-film.webp" width="720" alt="A screen recording of a memory film: the title “Lisbon, 13 Jan 2025” over a yellow church on a busy square, a cross-fade to a café with blue tiles, then a slow move over the fountain on Rossio square">
</p>

<table>
  <tr>
    <td><img src="docs/screenshots/linux-gnome-memories.jpg" width="420" alt="Memories: the photo of the day, Year in Review cards for 2026, 2025, 2024, 2014, 2013, 2012 and 2011, Through the Years with a portrait, and On This Day"></td>
    <td><img src="docs/screenshots/linux-gnome-year-in-review.jpg" width="420" alt="Year in Review 2025: the first card, “Your year in photos”, with nine photos and “2025 – 31 photos, 1 video”"></td>
  </tr>
  <tr>
    <td align="center">Memories</td>
    <td align="center">Year in Review</td>
  </tr>
</table>

**People** and faces appear when your server runs [Recognize](https://apps.nextcloud.com/apps/recognize): name them,
open all photos of a person, or play their film.

## Everywhere you've been

**Places** shows your photos on an OpenStreetMap map, grouped as you zoom; switch to a grid of places at any time. The
**travel globe** draws your trips on a 3D globe, with the distance and the photos of each trip. **Then and Now** finds
the spots you have photographed in different years, shows them side by side and makes a time-lapse video of them.

<table>
  <tr>
    <td><img src="docs/screenshots/clip-places.webp" width="420" alt="A screen recording of Places: a world map with photo clusters, zooming into Europe, where the clusters split up by city"></td>
    <td><img src="docs/screenshots/clip-globe.webp" width="420" alt="A screen recording of the travel globe: the globe turns under the mouse, with orange flight paths between the places of each trip, and the list of trips beside it"></td>
  </tr>
  <tr>
    <td align="center">Places</td>
    <td align="center">The travel globe</td>
  </tr>
</table>

<p align="center">
  <img src="docs/screenshots/linux-gnome-dark-then-and-now.jpg" width="860" alt="Then and Now in dark mode: pairs of photos of the same place years apart – Edinburgh 2009 and 2026, Queenstown 2011 and 2025, Eminönü 2009 and 2025, Rome 2010 and 2025, Lisbon 2012 and 2025, Prague 2019 and 2026">
</p>

## Find any photo

Type the way you think: “Lisbon 2025” becomes chips for a place and a year, and each chip can be removed or changed.
Search looks at places, dates, file names, albums, tags and people, and at captions where your server makes them. The
**command palette** (Ctrl+K) jumps to any album, place or page and runs any command. On Linux your albums, people and
places also show up in **KRunner** and the **GNOME Shell** search.

<table>
  <tr>
    <td><img src="docs/screenshots/clip-search.webp" width="420" alt="A screen recording of search: “Lisbon 2025” typed into the sidebar's search field becomes a place chip “Lisbon” and a date chip “2025”, with the twelve photos from January 2025"></td>
    <td><img src="docs/screenshots/linux-gnome-command-palette.jpg" width="420" alt="The command palette over the albums: “Lis” finds the place Lisbon, the album Lisbon 2025, Places and “Search Photos for Lis”"></td>
  </tr>
  <tr>
    <td align="center">Search in your own words</td>
    <td align="center">The command palette</td>
  </tr>
</table>

## Edit without losing the original

Edits are saved as a small recipe next to your photo on your Nextcloud, never in the photo itself, so they can be
changed or undone at any time — and they are **the same recipes as in the Apple app**: edit on your Mac or iPhone,
continue on your PC, and the other way round. Light, colour, crop and rotate, filters, curves, a colour mixer, a sky
mask, a **Remove** brush for dust and small distractions, a RAW panel, Live Photo effects (loop, bounce, long exposure)
and presets shared with the Apple app. The live preview runs on the graphics card; copy the edits of one photo and paste
them onto others. **Apply to File** writes the result into the photo and keeps the original as a version on your
Nextcloud, and **Edit in…** opens the photo in another editor and uploads what you save.

<p align="center">
  <img src="docs/screenshots/clip-editor.webp" width="860" alt="A screen recording of the editor: the fountain on Rossio square in Lisbon gets brighter, warmer and more colourful as the sliders move, a vignette darkens the corners, the original shows for a moment, then the Presets panel opens">
</p>

Masks for the subject, the background and people need image segmentation from the operating system. The app has none
on Linux and does not use Windows' own AI yet, so these masks change nothing there; recipes made in the Apple app keep
them.

## Albums, sharing and smart albums

Create albums, set their cover, add photos from the grid or by dropping files on them, and share them with other users
or with anyone through a public link; albums others share with you are in **Shared**. A public album link opens in a
window of its own, without an account. **Smart albums** fill themselves from rules — dates, places, people, albums,
tags, cameras and lenses, favourites, photos or videos — and they are the same smart albums as in the Apple app. Tags,
folders, the Archive and Recently Deleted are there too. Albums, places and any selection can be **kept offline**, and
smart offline keeps the photos you are likely to open next.

<p align="center">
  <img src="docs/screenshots/linux-kde-albums.jpg" width="860" alt="All Albums on KDE Plasma: Lisbon 2025, Rome 2021, Vienna 2019, Prague 2019, Barcelona 2014 and Berlin 2014 as cards with their covers">
</p>

## Tools for photographers

Rate with 1–5, pick with P and reject with X — in the grid, the viewer or the full-screen **culling view** with its
loupe, focus peaking, clipping warnings and histogram. **Compare** puts two to four photos side by side, **Similar
Photos** finds the other shots of a moment, and **Insights** shows which cameras, lenses, focal lengths and apertures
you use. **Clean Up** gathers duplicates, similar shots, large videos and screenshots and says how much space each would
free. Fix the dates and places of many photos at once, rename with patterns, geotag from a GPX or KML track, and let
folder rules sort new photos into date folders and albums.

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

- **Backup** watches the folders you choose and uploads new photos and videos in full quality. Before the first run it
  says what is already on your Nextcloud — uploaded by the phone apps, the web or another PC — and never uploads it
  twice. Photos that are not backed up yet carry a badge in the Library, and **Back Up Now** sends them at once.
- **Memory cards, cameras and phones:** plug them in and import their new photos, or let the app do it every time.
- **Import Library** reads a Google Takeout or an iCloud Photos export, also straight from its ZIP files, and keeps
  dates, albums and favourites.
- **Upload** files and folders by drag and drop, from the file manager (Send to, Dolphin, Files) or from the command
  line, into the folder and album you choose. Large files go up in chunks and resume.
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

A **photo of the day**; the desktop **wallpaper** (and on Windows the lock screen) changing to your favourites or an
album; a full-screen **photo frame** that keeps the display awake; a **screensaver** on Windows; **Guest Mode** to hand
over the PC showing one album and nothing else; and **Add from Phone** — a QR code that lets any phone upload into an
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

## More screenshots

<table>
  <tr>
    <td><a href="docs/screenshots/linux-gnome-library.jpg"><img src="docs/screenshots/linux-gnome-library.jpg" width="205" alt="The Library on GNOME, grouped by month"></a></td>
    <td><a href="docs/screenshots/linux-gnome-viewer.jpg"><img src="docs/screenshots/linux-gnome-viewer.jpg" width="205" alt="The viewer with the info panel"></a></td>
    <td><a href="docs/screenshots/linux-gnome-places.jpg"><img src="docs/screenshots/linux-gnome-places.jpg" width="205" alt="Places on a world map"></a></td>
    <td><a href="docs/screenshots/linux-gnome-travel.jpg"><img src="docs/screenshots/linux-gnome-travel.jpg" width="205" alt="The travel globe and the list of trips"></a></td>
  </tr>
  <tr>
    <td align="center">Library</td><td align="center">Viewer and info</td><td align="center">Places</td><td align="center">Travel</td>
  </tr>
  <tr>
    <td><a href="docs/screenshots/linux-gnome-people.jpg"><img src="docs/screenshots/linux-gnome-people.jpg" width="205" alt="People found by Recognize, and an unnamed face"></a></td>
    <td><a href="docs/screenshots/linux-gnome-search.jpg"><img src="docs/screenshots/linux-gnome-search.jpg" width="205" alt="Search for “Lisbon 2025” with a place and a date chip"></a></td>
    <td><a href="docs/screenshots/linux-gnome-editor.jpg"><img src="docs/screenshots/linux-gnome-editor.jpg" width="205" alt="The editor's Adjust panel"></a></td>
    <td><a href="docs/screenshots/linux-gnome-editor-presets.jpg"><img src="docs/screenshots/linux-gnome-editor-presets.jpg" width="205" alt="The editor's presets"></a></td>
  </tr>
  <tr>
    <td align="center">People</td><td align="center">Search</td><td align="center">Adjust</td><td align="center">Presets</td>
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

## Requirements

- **Server:** Nextcloud 33 or later with its [Photos](https://github.com/nextcloud/photos) app (included with
  Nextcloud). Newer Photos versions add features, which the app switches on by itself.
- **Optional server apps:** [Recognize](https://apps.nextcloud.com/apps/recognize) for People; Notifications, Tags and
  Trash bin for notifications, tags and Recently Deleted.
- **PC:** Windows 11 (x64), or a current Linux desktop (x86_64) — GNOME, KDE Plasma or another one, on Wayland or X11.

## Contributing

Building, running and testing the app: [docs/DEVELOPING.md](docs/DEVELOPING.md) and [docs/TESTING.md](docs/TESTING.md).
The specification is [docs/SPEC.md](docs/SPEC.md), and what is built and how it was verified is
[docs/STATUS.md](docs/STATUS.md).

Pull requests against `main`, one feature or fix each, signed off ([DCO](https://developercertificate.org/)), with
tests for new logic and REUSE information for new files. Security issues: please report them as described at
[nextcloud.com/security](https://nextcloud.com/security/).

## Licence

GPL-2.0-or-later, see [LICENSE](LICENSE). The Nextcloud name, logo and app icon are trademarks of Nextcloud GmbH
(`LICENSES/LicenseRef-NextcloudTrademarks.txt`). The screenshots and screen recordings show the real app on Linux,
signed in to a test server with sample photos from Wikimedia Commons under their authors' licences, and OpenStreetMap
map tiles (`LICENSES/LicenseRef-Screenshots.txt`).
