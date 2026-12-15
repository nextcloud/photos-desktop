#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
# SPDX-License-Identifier: GPL-2.0-or-later
"""Fits the response tables of src/edit/EditFittedData.cpp to the Apple app's renderer (SPEC §7.3).

Three Core Image filters the Apple app uses have no published formula and cannot be matched with a closed form to the
golden-render limits: CIVibrance, CIHighlightShadowAdjust and the CIPhotoEffect looks. This script measures how they
map colours (through `golden-renders sample`, i.e. the Apple app's EditRendering) and fits compact models:

- vibrance: out = m + k (c - m) in linear light (m = mean of the channels), with k = min(T(x, a)/x, T(y, a)/y),
  x = (m - min)/m, y = (max - m)/(1 - m); T is a 17 × 33 table over (amount, x); a = amount × (1 - skin), skin a soft
  wedge in the chroma plane (12 parameters);
- highlights/shadows: out_c = F(c, max(c)) in sRGB, a 17 × 17 table over (sqrt(max), c / max) per amount (highlights
  0…1, shadows −1…1, steps of 0.125);
- photo effects: an 11 × 11 × 11 table each (sRGB in and out, trilinear), least squares over random colours.

Needs Python 3 with numpy and scipy, and a built golden-renders (see README.md). Writes the C++ file given as argument.
"""

import itertools
import json
import subprocess
import sys

import numpy as np
import scipy.sparse as sp
from scipy.optimize import least_squares
from scipy.sparse.linalg import lsqr

TOOL = sys.argv[1]
OUT = sys.argv[2]
rng = np.random.default_rng(1)


def sample(recipe, colors):
    out = subprocess.run([TOOL, "sample"], input=json.dumps({"recipe": recipe, "colors": np.asarray(colors).tolist()}).encode(),
                         capture_output=True, check=True).stdout.decode()
    return np.array([list(map(float, line.split())) for line in out.strip().split("\n")])


def lin(v):
    v = np.asarray(v, dtype=float)
    a = np.abs(v)
    return np.sign(v) * np.where(a <= 0.04045, a / 12.92, ((a + 0.055) / 1.055) ** 2.4)


def srgb(v):
    v = np.asarray(v, dtype=float)
    a = np.abs(v)
    return np.sign(v) * np.where(a <= 0.0031308, a * 12.92, 1.055 * a ** (1 / 2.4) - 0.055)


def lab(c):
    l = lin(np.clip(c, 0, 1))
    m = np.array([[0.4124564, 0.3575761, 0.1804375], [0.2126729, 0.7151522, 0.0721750], [0.0193339, 0.1191920, 0.9503041]])
    xyz = l @ m.T / np.array([0.95047, 1, 1.08883])
    d = 6 / 29
    f = np.where(xyz > d ** 3, np.cbrt(np.maximum(xyz, 0)), xyz / (3 * d * d) + 4 / 29)
    return np.stack([116 * f[:, 1] - 16, 500 * (f[:, 0] - f[:, 1]), 200 * (f[:, 1] - f[:, 2])], 1)


def sstep(t):
    t = np.clip(t, 0, 1)
    return t * t * (3 - 2 * t)


# MARK: Vibrance

VIB_AMOUNTS = np.linspace(-1, 1, 17)
VIB_X = np.linspace(0, 1, 33)


def vibrance_table():
    xs = VIB_X[1:]
    m = 0.2
    rows = []
    for x in xs:  # a primary colour of mean m with (m - min)/m = x
        a = m * (1 - x)
        rows.append([a, 3 * m - 2 * a, a])
    c = srgb(np.array(rows))
    l = lin(c)
    mean = l.mean(1, keepdims=True)
    xm = ((l.mean(1) - l.min(1)) / l.mean(1))
    table = np.zeros((17, 33))
    for i, amount in enumerate(VIB_AMOUNTS):
        o = lin(sample({"adjustments": {"vibrance": float(amount)}}, c))
        d = l - mean
        e = o - mean
        k = (d * e).sum(1) / (d * d).sum(1)
        table[i, 1:] = np.interp(xs, xm, k * xm)
    return table


def t_curve(table, x, a):
    ai = np.clip((a + 1) * 8, 0, 16 - 1e-9)
    i0 = np.floor(ai).astype(int)
    fa = ai - i0
    xi = np.clip(x * 32, 0, 32 - 1e-9)
    j0 = np.floor(xi).astype(int)
    fx = xi - j0
    v0 = table[i0, j0] * (1 - fx) + table[i0, j0 + 1] * fx
    v1 = table[i0 + 1, j0] * (1 - fx) + table[i0 + 1, j0 + 1] * fx
    return v0 * (1 - fa) + v1 * fa


def skin(u, v, maxs, x, p):
    rho = np.hypot(u, v)
    w = p[0] * np.clip(rho * p[1], 0, 1)
    for i in range(2):
        a, off, soft = p[2 + 3 * i:5 + 3 * i]
        w = w * sstep((u * np.cos(a) + v * np.sin(a) - off) / abs(soft) + 0.5)
    w = w * (1 - sstep((x - p[8]) / abs(p[9]) + 0.5))
    w = w * (1 - sstep((maxs - p[10]) / abs(p[11]) + 0.5))
    return w


def vibrance_model(table, c, amount, p):
    l = lin(c)
    m = l.mean(1)
    mn = l.min(1)
    mx = l.max(1)
    ok = (m > 1e-6) & (mx - mn > 1e-7)
    ms = np.where(ok, m, 1)
    d = (l - ms[:, None]) / ms[:, None]
    u = d[:, 0] - (d[:, 1] + d[:, 2]) / 2
    v = (d[:, 1] - d[:, 2]) * np.sqrt(3) / 2
    x = np.clip((ms - mn) / ms, 1e-6, 1)
    y = np.clip((mx - ms) / np.maximum(1 - ms, 1e-6), 1e-6, 1)
    a = amount * (1 - skin(u, v, c.max(1), x, p))
    k = np.minimum(t_curve(table, x, a) / x, t_curve(table, y, a) / y)
    k = np.where(ok, k, 1)
    return np.clip(srgb(ms[:, None] + k[:, None] * (l - ms[:, None])), 0, 1)


def fit_skin(table):
    c = rng.random((2500, 3))
    amounts = [0.3, 0.7, 1.0, -0.3, -0.7, -1.0]
    apple = {a: np.clip(sample({"adjustments": {"vibrance": a}}, c), 0, 1) for a in amounts}
    p0 = np.array([0.85, 9.9, -0.513, 0.107, 0.289, 1.767, -0.506, 0.188, 3.0, 0.1, 0.95, 0.1])
    res = least_squares(lambda p: np.concatenate([(lab(vibrance_model(table, c, a, p)) - lab(apple[a])).ravel() for a in amounts]),
                        p0, loss="soft_l1", max_nfev=300)
    return res.x


# MARK: Highlights and shadows

HS_N = 17


def hs_basis(c, mx):
    gm = np.sqrt(np.clip(mx, 0, 1)) * (HS_N - 1)
    r = np.where(mx > 1e-9, np.clip(c / np.maximum(mx, 1e-9), 0, 1), 0) * (HS_N - 1)
    i0 = np.clip(np.floor(gm).astype(int), 0, HS_N - 2)
    fi = gm - i0
    j0 = np.clip(np.floor(r).astype(int), 0, HS_N - 2)
    fj = r - j0
    rows = np.repeat(np.arange(len(c)), 4)
    cols = np.stack([i0 * HS_N + j0, i0 * HS_N + j0 + 1, (i0 + 1) * HS_N + j0, (i0 + 1) * HS_N + j0 + 1], 1).ravel()
    w = np.stack([(1 - fi) * (1 - fj), (1 - fi) * fj, fi * (1 - fj), fi * fj], 1).ravel()
    return sp.csr_matrix((w, (rows, cols)), shape=(len(c), HS_N * HS_N))


def hs_smoother():
    rows, cols, data = [], [], []
    k = 0
    for i in range(HS_N):
        for j in range(HS_N):
            for di, dj in [(1, 0), (0, 1)]:
                if i + 2 * di < HS_N and j + 2 * dj < HS_N:
                    for t, wt in [(0, 1), (1, -2), (2, 1)]:
                        rows.append(k)
                        cols.append((i + t * di) * HS_N + (j + t * dj))
                        data.append(wt)
                    k += 1
    return sp.csr_matrix((data, (rows, cols)), shape=(k, HS_N * HS_N))


def hs_colours():
    c = rng.random((8000, 3))
    g = np.linspace(0, 1, 65)
    z = rng.random((1500, 3))
    z[np.arange(1500), rng.integers(0, 3, 1500)] = 0
    ng = np.clip(rng.random((1500, 1)) + rng.normal(0, 0.05, (1500, 3)), 0, 1)
    return np.concatenate([c, np.stack([g, g, g], 1), z, ng])


def hs_monotone(table):
    """Least squares leaves wiggles of a few thousandths; Core Image's mapping is monotone in the channel (r) and, for
    greys (r = 1), in the brightness."""
    t = table.reshape(HS_N, HS_N).copy()
    t[:, HS_N - 1] = np.maximum.accumulate(t[:, HS_N - 1])
    t = np.maximum.accumulate(t, axis=1)
    return t.ravel()


def hs_fit(recipe, c, smoother):
    o = sample({"adjustments": recipe}, c)
    mx = c.max(1)
    b = sp.vstack([hs_basis(c[:, k], mx) for k in range(3)])
    y = np.concatenate([o[:, k] for k in range(3)])
    a = sp.vstack([b, 0.02 * smoother])
    return hs_monotone(lsqr(a, np.concatenate([y, np.zeros(smoother.shape[0])]), atol=1e-10, btol=1e-10, iter_lim=20000)[0])


# MARK: Photo effects

FILTERS = ["vivid", "vividWarm", "vividCool", "dramatic", "mono", "silvertone", "noir"]
LUT_N = 11


def lut_basis(c, n):
    g = np.clip(c, 0, 1) * (n - 1)
    i0 = np.clip(np.floor(g).astype(int), 0, n - 2)
    f = g - i0
    rows, cols, w = [], [], []
    for dr, dg, db in itertools.product((0, 1), repeat=3):
        ww = (f[:, 0] if dr else 1 - f[:, 0]) * (f[:, 1] if dg else 1 - f[:, 1]) * (f[:, 2] if db else 1 - f[:, 2])
        rows.append(np.arange(len(c)))
        cols.append(((i0[:, 2] + db) * n + (i0[:, 1] + dg)) * n + (i0[:, 0] + dr))
        w.append(ww)
    return sp.csr_matrix((np.concatenate(w), (np.concatenate(rows), np.concatenate(cols))), shape=(len(c), n ** 3))


def fit_lut(name):
    grid = np.stack(np.meshgrid(*[np.linspace(0, 1, LUT_N)] * 3, indexing="ij"), -1).reshape(-1, 3)
    c = np.concatenate([rng.random((12000, 3)), grid])
    o = sample({"filter": name}, c)
    b = lut_basis(c, LUT_N)
    return np.stack([lsqr(b, o[:, k], atol=1e-10, btol=1e-10)[0] for k in range(3)], 1)


# MARK: Vignette

VIGNETTE_N = 33


def write_png(path, width, height, value):
    import struct
    import zlib
    raw = b"".join(b"\x00" + bytes([value] * width * 3) for _ in range(height))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def probe(png, recipe, workdir):
    import os
    rpath = os.path.join(workdir, "vignette.json")
    out = os.path.join(workdir, "vignette.f32")
    with open(rpath, "w") as f:
        json.dump(recipe, f)
    subprocess.run([TOOL, "probe", png, rpath, out], check=True)
    raw = open(out, "rb").read()
    nl = raw.index(b"\n")
    w, h = map(int, raw[:nl].split())
    return np.frombuffer(raw[nl + 1:], np.float32).reshape(h, w, 4)[:, :, :3].astype(float)


def vignette_profile():
    """CIVignette (radius 2) multiplies linear light by base(rho)^intensity, rho = distance from the centre over half
    the shorter side. base is sampled at 33 points over rho 0…2 (it is 0 beyond)."""
    import tempfile
    workdir = tempfile.mkdtemp()
    png = workdir + "/flat.png"
    w, h = 1024, 256
    write_png(png, w, h, 186)
    a = probe(png, {"adjustments": {"vignette": 1.0}}, workdir)
    f = lin(a[..., 0]) / lin(186 / 255)
    yy, xx = np.mgrid[0:h, 0:w]
    rho = np.hypot(xx + 0.5 - w / 2, yy + 0.5 - h / 2) / (min(w, h) / 2)
    out = []
    for t in np.linspace(0, 2, VIGNETTE_N):
        sel = np.abs(rho - t) < 0.006
        out.append(f[sel].mean() if sel.any() else 1.0)
    out[0] = 1.0
    out[-1] = 0.0
    return np.clip(np.array(out), 0, 1)


# MARK: Output

def floats(values, per_line=12):
    values = [f"{v:.5f}f" for v in np.asarray(values).ravel()]
    return ",\n".join("    " + ", ".join(values[i:i + per_line]) for i in range(0, len(values), per_line))


def main():
    print("vibrance table…", flush=True)
    vib = vibrance_table()
    print("vibrance skin protection…", flush=True)
    skin_p = fit_skin(vib)
    print("highlights/shadows…", flush=True)
    colours = hs_colours()
    smoother = hs_smoother()
    gm = (np.arange(HS_N) / (HS_N - 1)) ** 2
    identity = (gm[:, None] * (np.arange(HS_N) / (HS_N - 1))[None, :]).ravel()
    highlights = [identity if h == 1 else hs_fit({"highlights": float(h)}, colours, smoother) for h in np.arange(0, 1.0001, 0.125)]
    shadows = [identity if abs(s) < 1e-9 else hs_fit({"shadows": float(s)}, colours, smoother) for s in np.arange(-1, 1.0001, 0.125)]
    print("photo effects…", flush=True)
    luts = [fit_lut(name) for name in FILTERS]
    print("vignette…", flush=True)
    vignette = vignette_profile()
    with open(OUT, "w") as f:
        # Split so that REUSE does not read these lines as this script's own header.
        spdx = "SPDX"
        f.write(f"// {spdx}-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors\n")
        f.write(f"// {spdx}-License-Identifier: GPL-2.0-or-later\n//\n")
        f.write("// Generated by tools/golden-renders/fit-tables.py: response tables fitted to renders of the Apple app\n")
        f.write("// (CIVibrance, CIHighlightShadowAdjust, CIPhotoEffect*). Do not edit; regenerate (README.md there).\n\n")
        f.write('#include "EditFittedData.h"\n\nnamespace ncp::edit::fitted {\n\n')
        f.write(f"const float vibranceCurve[{vib.size}] = {{\n{floats(vib)}}};\n\n")
        f.write(f"const float vibranceSkin[{len(skin_p)}] = {{\n{floats(skin_p)}}};\n\n")
        f.write(f"const float highlightTables[{len(highlights) * HS_N * HS_N}] = {{\n{floats(np.concatenate(highlights))}}};\n\n")
        f.write(f"const float shadowTables[{len(shadows) * HS_N * HS_N}] = {{\n{floats(np.concatenate(shadows))}}};\n\n")
        f.write(f"const float filterLuts[{len(luts) * LUT_N ** 3 * 3}] = {{\n{floats(np.concatenate(luts))}}};\n\n")
        f.write(f"const float vignetteProfile[{len(vignette)}] = {{\n{floats(vignette)}}};\n\n")
        f.write("} // namespace ncp::edit::fitted\n")
    print("written", OUT)


if __name__ == "__main__":
    main()
