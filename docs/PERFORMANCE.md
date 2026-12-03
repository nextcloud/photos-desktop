# Performance

How the budgets of [SPEC §10](SPEC.md#10-performance-budgets) are measured, what was measured on 2026-11-28 (D8), what
was fixed, and what the reference PCs still have to show. The numbers below are from development machines; the budgets
are for the two reference PCs (mid-range Windows 11 and Fedora/GNOME laptops), which have not been measured yet.

## Method

### A synthetic 100 000-item library

`tests/test_perf.cpp` builds one library of 100 000 items: 15 years of photos in bursts of 25 a day, 2.5 % videos, 2 %
favourites, half of them geotagged around 40 cities with place names. Run on its own (`ctest -R test_perf`) it uses a
temporary database and prints one line per step; the asserted limits are loose so that debug builds on busy CI machines
pass, the budgets are in the table below.

For measuring the app, the same generator seeds a real profile:

```sh
# 1. Log in once with a profile of its own (here d8-perf), let the first sync finish, look at the grid at a few zoom
#    levels so that the preview cache has 256 and 1024 px files, then quit.
NCP_PROFILE=d8-perf PHOTOS_DEBUG_LOGIN='nc://login/server:http://localhost:8089&user:admin&password:admin' ./nextcloud-photos
# 2. Add 100 000 items (file ids 10 000 000…, ETag "synthetic") to that account's database.
NCP_PERF_SEED_DB=<data>/accounts/<account>/library.sqlite ./build/tests/test_perf
# 3. Give them pictures: hard links to the account's existing previews (no extra space).
tools/perf-link-previews.py <cache>/<account>
# 4. Keep the links while measuring: a large cache limit (the trim would otherwise remove most of them).
NCP_PROFILE=d8-perf nextcloud-photos --automation "d8-cache-limit 107374182400"
```

The synthetic items survive incremental syncs (they are only removed by a reconciliation walk, which a large library
gets rarely, and then only after the mass-delete confirmation of an hour). Opening one in the viewer fails (there is no
such file on the server); the grid, timeline, search, memories and map work on them.

### In the app: `PerfProbe` and the automation hook

`src/ui/PerfProbe.*` (a QML singleton attached to the main window) records:

- **Cold start**: milliseconds from the process start (a clock started during static initialisation) to the first
  frame swapped in which at least 90 % of the grid's tiles in view show their preview (`PhotoGrid::tileCounts`; a video
  or RAW without a server preview stays a placeholder). `--automation d8-perf` → `firstGridMs`.
- **Frames while scrolling**: `--automation "d8-scroll 3000 6"` scrolls the active grid at a constant 3000 px/s for six
  seconds (as a steady wheel or touchpad scroll) and records the interval between `QQuickWindow::frameSwapped` signals
  and the render thread's time from `beforeRendering` to `afterRendering`. `d8-perf` → `frames`: p50/p95/p99/max
  interval, dropped frames (intervals above 1.5 refresh periods, counted in periods), the refresh rate of the screen.
- **Memory**: the physical footprint on macOS (`task_vm_info.phys_footprint`, what Activity Monitor shows; GPU memory
  included because the memory is unified), the resident set on Linux (`/proc/self/statm`), the working set on Windows;
  sampled every 30 frames while recording (`residentMB`).

Zoom levels are set with `zoom-in`/`zoom-out` (0 = 2 columns … 8 = 18–19 columns at 1280 × 820).

## Results

### Algorithms on 100 000 items (`test_perf`, debug builds)

| Step | Mac (M5 Max) | devel (Linux VM, 4 vCPU, GCC 15) | Budget |
|---|---|---|---|
| Index 100 000 items (upsert with FTS triggers) | 2.3 s | 3.0 s | initial index complete < 10 min |
| Timeline query (all grid rows) | 44 ms | 44 ms | part of the cold start (< 1.5 s) |
| Timeline grouping and layout (day sections) | 2 ms | 1 ms | part of the cold start |
| Search: text (trigram FTS) / place / place + favourites | < 1 ms each | ≤ 1 ms each | < 100 ms |
| Memories: read rows / on this day / trips / year recap | 20 / 9 / 57 / **35** ms (was **415**) | 19 / 5 / 50 / 13 ms | off the GUI thread |
| Map: read 50 000 geotagged points | 30 ms | 26 ms | – |
| Map: build the clusterer / clusters at zoom 2 / at zoom 12 | 6 / 3 / 0 ms | 3 / 2 / 0 ms | < 200 ms per region change |
| Cache: importance tiers of 100 000 photos | 27 ms (was **7.2 s** before `Scorer`) | 26 ms | < 1 s (Apple §18.2.2) |
| Cache: eviction plan of 300 000 files | 15 ms | 37 ms | – |

### The app with 100 000 items

| Measurement | Mac, release (RelWithDebInfo), 120 Hz, 2× | Mac, debug | devel, debug, Xvfb + llvmpipe, 1× | Budget |
|---|---|---|---|---|
| Cold start → cached timeline visible (3 runs) | 891, 788, 786 ms | 900, 776, 768 ms | 524, 555, 555 ms | < 1.5 s |
| Scrolling, 2 columns (p50 / p99 / max interval, dropped of 720) | 8.33 / 8.74 / 16.7 ms, 1 | 8.33 / 8.62 / 8.8 ms, 0 | 8.2 / 17.4 / 20.2 ms, 0 (714 frames, no vsync) | no dropped frames at 60 Hz (120 Hz where available) |
| Scrolling, 4 columns | 8.33 / 8.61 / 16.6 ms, 1 | 8.33 / 8.69 / 16.6 ms, 1 | 6.7 / 14.8 / 15.5 ms, 0 | |
| Scrolling, 6 columns | 8.33 / 8.68 / 9.1 ms, 0 | 8.32 / 8.69 / 9.5 ms, 0 | 6.9 / 15.0 / 16.4 ms, 0 | |
| Scrolling, 10 columns | 8.34 / 8.75 / 25.1 ms, 2 | 8.33 / 8.73 / 16.2 ms, 1 | 9.0 / 16.4 / 17.5 ms, 0 | |
| Scrolling, 18–19 columns | 8.33 / 8.62 / 9.1 ms, 0 | 8.33 / 8.71 / 16.7 ms, 1 | 11.5 / 16.7 / 18.3 ms, 0 (582 frames) | |
| Memory after start (idle, Library) | 620–770 MB footprint | 760 MB footprint | 430–460 MB RSS | – |
| Memory, peak while scrolling | 1.07–1.42 GB footprint | 1.03–1.25 GB footprint | 0.82–0.97 GB RSS | < 600 MB resident, GPU textures < 512 MB |
| Trim of the disk cache (200 466 files, 11.4 GB → 2 GB, 89 000 removed) | 7.9 s on the pipeline's thread | – | – | (not a budget; never on the GUI thread) |

Reading:

- **Cold start and grid scrolling meet the budgets** on both machines, at every zoom level: on the Mac's 120 Hz display
  1–2 frames of 720 were late per six-second run (a single 16–25 ms frame, when a new month's header images are made);
  under Xvfb there is no vsync and the software renderer drew 97–119 frames a second with no interval above 20.2 ms.
  llvmpipe numbers are a lower bound for a real GPU but say nothing about a laptop's iGPU driver or Wayland.
- **Memory is over the budget.** Most of it is pictures: textures of 1024 px previews for tiles of about 460 device
  pixels (5 columns at 2×), the decoded previews behind them, and memory macOS's allocator and the Metal driver keep
  after they are freed ("Owned physical footprint (unmapped) (graphics)" 270–410 MB, "Malloc Small" 115–530 MB). The
  Linux figure is the resident set of a debug build with a software renderer, whose textures live in the process.

### Fixed while measuring

- **Grid textures had no size budget**: the scene-graph cache kept the last 900 textures whatever their size, up to
  2.7 GB at the 1024 px bucket. Now 160 MB per grid (and still at most 900), least recently drawn first
  (`GridRootNode::trim`).
- **Decoded previews**: an LRU of 192 MB with the memory-pressure policy of Apple §18.2.4 (`MemoryImageCache`) instead
  of a 768 MB `QCache`.
- **Year in review** over 100 000 items: 415 → 35 ms (one time-zone conversion per month met instead of one per item,
  `Memories.cpp`).
- **Cache importance** over 100 000 photos: 7.2 s → 27 ms (the calendar work done once per ranking, `CacheImportance::Scorer`).
- The disk cache's limit setting was never applied (always 4 GB); it is now the setting or a twentieth of the free
  space (Settings › Storage › Previews), trimmed by importance and age (Apple §18.2.3).

### Memory while scrolling (memory-perf, 2026-11-29)

Same method (debug builds, Mac, 1280 × 820 at 2×, 120 Hz, the 100 000-item profile, 3000 px/s for six seconds), each
zoom level in a fresh process, `main` (8d54a4b) against this branch, one after the other. The Mac was shared with other
agents' builds (load average 12–15), so frame times and the cold start vary by ±0.5 s between runs; the memory figures
repeat within ±30 MB.

| Columns | Peak footprint before → after | After the scroll before → after | Idle after start | Dropped frames before / after |
|---|---|---|---|---|
| 2 | 1003 → 899 MB | 874 → 765 MB | 763 → 681 MB | 31 / 9 |
| 4 | 1066 → 847 MB | 907 → 755 MB | 763 → 675 MB | 0 / 25 (before the change below) |
| 5 | 1104 → 823 MB | 934 → 585–734 MB | 756 → 657–679 MB | 0–4 / 8 |
| 8 | 1069 → 870 MB | 933 → 736 MB | 761 → 660–690 MB | 0 / 0 (rerun) |
| 18–19 | 1174 → 1027 MB | 1038 → 888 MB | 761 → 653 MB | 0 / 2 |

The first "after" runs dropped more frames (9–63 of 720) and started slower (1.3–1.8 s): the allocator release ran every
two seconds *during* the scroll and stalled other threads' allocations. It now runs only when scrolling settles. Final
runs of the branch: **cold start 944 / 985 / 988 ms** (before: 876–1025 ms), **2 columns 886 MB peak, 0 dropped
(p99 8.84 ms); 5 columns 825 MB, 1 dropped (p99 8.82 ms); 19 columns 1053 MB, 0 dropped (p99 8.78 ms)**.

What changed:

- **Previews are decoded to the tile's size** (`domain::TileDecode`, `media::decodeFileForTile`): a 460 px tile of the
  1024 bucket was a 1024 × 768 decode and texture (3 MB), now 614 × 460 (1.1 MB), bucketed in steps of a quarter so a
  zoom level shares its decodes; a larger decode at most half as large again is shown as it is. QML Images' `sourceSize`
  is honoured by the preview provider (memory cards got 1024 px decodes).
- **Half-size tiles while scrolling fast** (more than two screens a second): from the smaller bucket, a quarter of the
  bytes; 150 ms after the scroll slows the tiles in view get their full size.
- **Smaller caches**: decoded previews 96 MB (was 192), textures of a grid 64 MB (was 160); the textures of the frame
  being drawn always stay.
- **Scene-graph nodes are reused** frame to frame instead of all deleted and made again.
- **The allocator's freed blocks are given back** when scrolling settles (`media::MemoryTrim`: macOS
  `malloc_zone_pressure_relief`, glibc `malloc_trim`, Windows `_heapmin`).

Where the rest is (`footprint` and `memory-stats` while scrolling 5 columns): about 430 MB is the graphics driver's
("Owned physical footprint (unmapped) (graphics)"), of which our textures are 67 MB; **a minimal Qt Quick window that
animates a rectangle takes 171 MB of it on this Mac** (`qml` with a 1280 × 820 window, 260 MB footprint in all), and the
rest is memory Metal keeps after textures and staging buffers were freed (it becomes "reclaimable" a few seconds after
the scroll; the OpenGL backend keeps far less: 57 MB idle). The heap is about 220 MB at idle (QML, 100 000 grid items:
14 MB, fonts) and grows by the decoded-preview budget while scrolling; swap-chain surfaces 48–64 MB. Tried without
effect: an autorelease pool around every frame of the render thread, `QQuickWindow::releaseResources()`, the basic
render loop (it gives the driver's memory back sooner after a scroll, not during it).

**Budget:** the footprint on the Mac counts GPU memory (unified memory), so it is the sum of the two budgets of the
archived spec's §12 ("resident < 600 MB, GPU textures < 512 MB"; SPEC §10 now has one: < 800 MB working set); with
the driver's own ~170 MB the app stays at 0.82–1.03 GB while scrolling and returns to 0.6–0.9 GB. The CPU side alone
(footprint minus graphics and surfaces) is about 400 MB at the peak, and the textures are far below 512 MB: on the
reading "resident < 600 MB, GPU textures < 512 MB" the budget is met; on the reading "the whole footprint < 600 MB" it is
not, and cannot be with Qt Quick on Metal at 2× (the empty window is 260 MB). The Linux RSS (no GPU memory in it) is the
number to check on the reference PCs.

## What the reference PCs still need

1. **The measurements above on both reference PCs** (release builds; Windows 11 at 125 % with an Intel/AMD iGPU and
   D3D11, Fedora GNOME on Wayland with Mesa): the same `d8-perf`/`d8-scroll` runs (set `NCP_AUTOMATION=1` for release
   builds), plus a 60 Hz panel to check that "dropped" is zero there too.
2. **Memory**: decodes at the tile's size, fast-scroll tiles and smaller caches are done (above). Measure the resident
   set and GPU memory on Windows (Task Manager's dedicated/shared GPU memory, PIX) and on Linux (RSS, `intel_gpu_top`/
   `radeontop`); if Metal's retention matters on Macs, the OpenGL backend or a texture pool (one `QRhiTexture` per size,
   reused) are the next things to try.
3. **The budgets this round did not measure**: click → viewer 1024 preview (< 150 ms cached), a 24 MP JPEG as default
   viewer (< 300 ms), incremental sync without changes (< 500 ms), the first-screen time of an initial index of 100 000
   items against a real server, a backup scan of 100 000 unchanged local files, and the editor slider on the GPU path
   (< 33 ms). The probe's frame recording also works for the editor and the viewer.
4. Fractional scaling (125 %, 150 %) and 4K: buckets and texture sizes change with the device pixel ratio.
