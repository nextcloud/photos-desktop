# Upstream requests

Things this app cannot fix by itself: they need a change in Nextcloud server or its Photos app, and fixing them there
helps every client (web, Apple, Android, this app). Each entry is written so it can be filed as an issue as it is.
Observed against the test servers in [STATUS.md](STATUS.md) (Nextcloud 33, Photos as shipped).

## 1. Capture dates before 1970 are replaced by the upload date

**Where:** nextcloud/photos (the `photos-original_date_time` metadata) · **Affects:** scanned prints, archives,
family history.

A photo whose EXIF `DateTimeOriginal` is before 1 January 1970 (a negative Unix time) gets the file's upload or
modification time as `nc:metadata-photos-original_date_time`. The timeline then shows a 1962 portrait among this
week's photos, and every client sorts it wrongly.

**Expected:** negative timestamps are stored and returned as they are (the property is a signed integer; clients parse
it as a number). If a sentinel for "no date" is needed, use the absence of the property, not 0 or the upload time.

**This app meanwhile:** shows what the server says; it has no way to tell a corrected date from a real one.

## 2. No EXIF metadata for RAW and HEIC files

**Where:** nextcloud/server (files metadata providers) and nextcloud/photos · **Affects:** photographers.

For JPEG the server extracts camera, lens, exposure and GPS; for HEIC and camera RAW files (`.dng`, `.cr2`, `.cr3`,
`.nef`, `.arw`, `.raf`, `.orf`, `.rw2`) it extracts nothing, so they have no place on the map, no camera in Insights or
smart albums, and often no capture date.

**Expected:** the same metadata for HEIC and the common RAW formats, for example by reading the TIFF/EXIF block that
all of these formats embed (with exiftool or Imagick where the server has them).

**This app meanwhile:** reads HEIC and RAW locally for thumbnails and editing; Insights and smart albums miss these
files' cameras.

## 3. `.cr3` has no MIME type

**Where:** nextcloud/server (`resources/config/mimetypemapping.dist.json`) · **Affects:** Canon EOS R and newer.

Canon's CR3 files are served as `application/octet-stream`, so the Photos app does not list them and no client treats
them as images. Proposed mapping: `"cr3": ["image/x-canon-cr3"]`, next to the existing `cr2` entry.

**This app meanwhile:** recognises `.cr3` by its extension once it sees the file (folders, backup, local viewer).

## 4. Searching by what a photo shows

**Where:** nextcloud/photos, Recognize, Assistant · **Affects:** everyone.

The app already searches Recognize's labels ("Shows: dog") and the captions the server writes (`photos-caption`). Most
servers have neither. A documented, optional way for the server to provide labels or captions (Recognize, or an
Assistant task when an administrator enables one) would make "dog on the beach" work everywhere,
without any client shipping a model of its own.

## Not upstream: subject masks on Windows

The editor's subject, background and people masks need image segmentation from the operating system. On Windows the
Windows App SDK's AI imaging APIs (object extraction) could provide it on PCs that support them; this is work in this
repository (`src/platform/windows`), not upstream, and needs a Copilot+ class PC to develop and test.
