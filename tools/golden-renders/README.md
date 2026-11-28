# Golden renders

The desktop app renders edit recipes itself (SPEC §7.3, `src/edit/EditRenderer`). To show photos edited on an iPhone
or Mac the way the Apple app shows them, its renderer is compared with renders the **Apple app's own renderer** made
of the same pictures and recipes: `tests/fixtures/edit-golden/`, checked by `tests/test_editgolden.cpp` (CIEDE2000 per
pixel: mean ≤ 1.0 and largest ≤ 3.0 per image; a few cases raise the largest with a reason in `cases.json`).

This folder is a small Swift package that links the Apple app's `PhotosMedia` library (from a checkout of
nextcloud/photos-apple, by local path; nothing in that checkout is changed) and calls its `EditRendering`.

## What is in the fixtures

- `cases.json` — the cases: a name, the input picture and the recipe (`format`, `version`, `updatedAt` are filled in).
- `input/` — three pictures drawn from code by `Sources/GoldenRenders/TestImages.swift` (free of rights, the same on
  every run): `chart` (flat colour patches: every point-wise formula), `scene` (sky, sun, hills, house, tree, face:
  tones, the sky mask, sharpness, vignette, geometry) and `noisy` (the scene with grain and colour blotches).
- `apple/` — the Apple app's render of each case (`EditRendering.rendition`, 8-bit sRGB, over black where a straightened
  edge is partly covered).

## Regenerating (Mac with Xcode)

```sh
cd tools/golden-renders
# PHOTOS_APPLE defaults to ~/Documents/Nextcloud/photos-ios
PHOTOS_APPLE=/path/to/photos-apple swift build -c release --scratch-path /tmp/golden-build
/tmp/golden-build/release/golden-renders ../../tests/fixtures/edit-golden            # inputs + all cases
/tmp/golden-build/release/golden-renders ../../tests/fixtures/edit-golden scene-crop # some cases
```

Add a case by adding an entry to `cases.json` and running the tool; then run `test_editgolden` (with
`NCP_GOLDEN_DUMP=/some/folder` it writes our render and a difference map per case).

## The fitted tables

Three Core Image filters have no published formula and could not be matched with closed forms: `CIVibrance`,
`CIHighlightShadowAdjust` and the `CIPhotoEffect` looks. `fit-tables.py` measures how the Apple app's renderer maps
colours (`golden-renders sample`, see below) and fits compact models; it writes `src/edit/EditFittedData.cpp`, which
the CPU renderer and the GPU shaders read. Regenerate after the Apple app changes its rendering:

```sh
python3 -m venv /tmp/fit && /tmp/fit/bin/pip install numpy scipy
/tmp/fit/bin/python fit-tables.py /tmp/golden-build/release/golden-renders ../../src/edit/EditFittedData.cpp
```

The other formulas were measured with the same tools and are written as code in `EditRenderer.cpp`, each with a comment
saying what was measured (colour controls and brightness in linear light, the sign of tint, the sharpening and noise
reduction kernels, the vignette profile, the straighten frame).

## Development commands

- `golden-renders sample` — reads `{"recipe": {…}, "colors": [[r, g, b], …]}` (sRGB 0…1) on stdin, prints each colour
  as the Apple app renders it (floats).
- `golden-renders probe <in.png> <recipe.json> <out.png|out.f32>` — one render, 16-bit PNG or raw floats.
- `golden-renders auto <in.png>` — the filters and parameters Core Image's auto-enhance picks for a picture.
