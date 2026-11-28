// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
#version 440
// The GPU renderer of edit recipes (SPEC §7.3): the point-wise steps of EDIT-FORMAT §4.1 — adjustments, curves, colour
// mixer, masks, filter, vignette — and the geometry, with the same formulas and tables as the CPU reference renderer
// (src/edit/EditRenderer.cpp; EditGpuPlan fills the uniforms and the table atlas). The spatial steps (removed
// objects, noise reduction, auto-enhance, sharpness) come done in the source texture.

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 fragColor;

struct MaskParams {
    vec4 controls; // exposure factor, contrast, brightness, saturation
    vec4 flags;    // has exposure, has controls, tone (1 shadows + 2 highlights), vibrance amount
    vec4 more;     // has white balance, inverted, channel, tone table base row
    vec4 wb0;
    vec4 wb1;
    vec4 wb2;
};

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float pad0;
    float pad1;
    float pad2;
    vec4 geomX;     // source uv x = dot(geomX.xyz, vec3(uv, 1))
    vec4 geomY;
    vec4 controls;  // exposure factor, contrast, brightness, saturation
    vec4 flags;     // has exposure, has controls, tone (1 shadows + 2 highlights), vibrance amount
    vec4 flags2;    // has white balance, has curves, has mixer, filter (0 none, 1…7)
    vec4 wb0;
    vec4 wb1;
    vec4 wb2;
    vec4 misc;      // vignette intensity, mask count, source width, source height
    vec4 skin0;     // vibrance skin protection (EditFittedData::vibranceSkin)
    vec4 skin1;
    vec4 skin2;
    MaskParams masks[4];
};

layout(binding = 1) uniform sampler2D source;
layout(binding = 2) uniform sampler2D atlas;
layout(binding = 3) uniform sampler2D maskTexture;

// Rows of the atlas (EditGpuPlan).
const int rowCurves = 0;
const int rowVibrance = 1;   // 17 rows × 33
const int rowShadows = 18;   // 17 rows × 17
const int rowHighlights = 35;
const int rowMixer = 52;     // 32 rows × 1024 (r + 32 g)
const int rowFilter = 84;    // 11 rows × 121 per filter, filters side by side every 121 columns
const int rowVignette = 95;  // 33

float toLinear(float v)
{
    float a = abs(v);
    float l = a <= 0.04045 ? a / 12.92 : pow((a + 0.055) / 1.055, 2.4);
    return v < 0.0 ? -l : l;
}

float toSrgb(float v)
{
    float a = abs(v);
    float s = a <= 0.0031308 ? a * 12.92 : 1.055 * pow(a, 1.0 / 2.4) - 0.055;
    return v < 0.0 ? -s : s;
}

vec3 toLinear3(vec3 c) { return vec3(toLinear(c.r), toLinear(c.g), toLinear(c.b)); }
vec3 toSrgb3(vec3 c) { return vec3(toSrgb(c.r), toSrgb(c.g), toSrgb(c.b)); }

vec4 at(int x, int y) { return texelFetch(atlas, ivec2(x, y), 0); }

float smoothStep01(float t)
{
    t = clamp(t, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

float toneLookup(int row, float c, float sqrtMax, float maxValue)
{
    float gm = clamp(sqrtMax, 0.0, 1.0) * 16.0;
    float r = (maxValue > 1e-9 ? clamp(c / maxValue, 0.0, 1.0) : 0.0) * 16.0;
    int i0 = min(15, int(gm));
    int j0 = min(15, int(r));
    float fi = gm - float(i0);
    float fj = r - float(j0);
    float a = mix(at(j0, row + i0).r, at(j0 + 1, row + i0).r, fj);
    float b = mix(at(j0, row + i0 + 1).r, at(j0 + 1, row + i0 + 1).r, fj);
    return mix(a, b, fi);
}

vec3 toneMap(vec3 p, int row)
{
    float m = max(p.r, max(p.g, p.b));
    float mc = clamp(m, 0.0, 1.0);
    float sm = sqrt(mc);
    return vec3(toneLookup(row, p.r, sm, mc), toneLookup(row, p.g, sm, mc), toneLookup(row, p.b, sm, mc));
}

float vibranceT(float x, float amount)
{
    float ai = clamp((amount + 1.0) * 8.0, 0.0, 16.0 - 1e-4);
    float xi = clamp(x, 0.0, 1.0) * 32.0;
    int i0 = min(15, int(ai));
    int j0 = min(31, int(xi));
    float fa = ai - float(i0);
    float fx = xi - float(j0);
    float v0 = mix(at(j0, rowVibrance + i0).r, at(j0 + 1, rowVibrance + i0).r, fx);
    float v1 = mix(at(j0, rowVibrance + i0 + 1).r, at(j0 + 1, rowVibrance + i0 + 1).r, fx);
    return mix(v0, v1, fa);
}

vec3 vibrance(vec3 p, float amount)
{
    vec3 l = toLinear3(p);
    float m = (l.r + l.g + l.b) / 3.0;
    float mn = min(l.r, min(l.g, l.b));
    float mx = max(l.r, max(l.g, l.b));
    if (m <= 1e-6 || mx - mn <= 1e-7 || m >= 1.0)
        return p;
    vec3 d = (l - vec3(m)) / m;
    float u = d.r - (d.g + d.b) / 2.0;
    float v = (d.g - d.b) * 0.8660254;
    float x = clamp((m - mn) / m, 1e-6, 1.0);
    float y = clamp((mx - m) / (1.0 - m), 1e-6, 1.0);
    float skin = skin0.x * clamp(length(vec2(u, v)) * skin0.y, 0.0, 1.0);
    skin *= smoothStep01((u * cos(skin0.z) + v * sin(skin0.z) - skin0.w) / abs(skin1.x) + 0.5);
    skin *= smoothStep01((u * cos(skin1.y) + v * sin(skin1.y) - skin1.z) / abs(skin1.w) + 0.5);
    skin *= 1.0 - smoothStep01((x - skin2.x) / abs(skin2.y) + 0.5);
    skin *= 1.0 - smoothStep01((max(p.r, max(p.g, p.b)) - skin2.z) / abs(skin2.w) + 0.5);
    float a = amount * (1.0 - skin);
    float k = min(vibranceT(x, a) / x, vibranceT(y, a) / y);
    return toSrgb3(vec3(m) + k * (l - vec3(m)));
}

// Exposure, contrast/brightness/saturation, highlights/shadows, vibrance, warmth/tint (EditRenderer::applyAdjustments).
vec3 adjust(vec3 p, vec4 ctl, vec4 flg, bool balance, vec4 m0, vec4 m1, vec4 m2, int toneRow)
{
    if (flg.x > 0.5)
        p = toSrgb3(toLinear3(p) * ctl.x);
    if (flg.y > 0.5) {
        vec3 l = toLinear3(p);
        float luma = dot(l, vec3(0.2125, 0.7154, 0.0721));
        p = toSrgb3(((vec3(luma) + (l - vec3(luma)) * ctl.w) - 0.5) * ctl.y + 0.5 + ctl.z);
    }
    int tone = int(flg.z + 0.5);
    if ((tone & 1) != 0)
        p = toneMap(p, toneRow);
    if ((tone & 2) != 0)
        p = toneMap(p, toneRow + 17);
    if (flg.w != 0.0)
        p = vibrance(p, flg.w);
    if (balance) {
        vec3 l = toLinear3(p);
        p = toSrgb3(vec3(dot(m0.xyz, l), dot(m1.xyz, l), dot(m2.xyz, l)));
    }
    return p;
}

vec3 curves(vec3 p)
{
    vec3 out3;
    for (int c = 0; c < 3; ++c) {
        float position = clamp(p[c], 0.0, 1.0) * 1023.0;
        int lower = min(1023, int(position));
        int upper = min(1023, lower + 1);
        float f = position - float(lower);
        out3[c] = mix(at(lower, rowCurves)[c], at(upper, rowCurves)[c], f);
    }
    return out3;
}

vec3 cubeLookup(vec3 p, int n, int row, int column)
{
    vec3 f = clamp(p, 0.0, 1.0) * float(n - 1);
    ivec3 i0 = min(ivec3(n - 2), ivec3(f));
    vec3 t = f - vec3(i0);
    vec3 c000 = at(column + i0.r + n * i0.g, row + i0.b).rgb;
    vec3 c100 = at(column + i0.r + 1 + n * i0.g, row + i0.b).rgb;
    vec3 c010 = at(column + i0.r + n * (i0.g + 1), row + i0.b).rgb;
    vec3 c110 = at(column + i0.r + 1 + n * (i0.g + 1), row + i0.b).rgb;
    vec3 c001 = at(column + i0.r + n * i0.g, row + i0.b + 1).rgb;
    vec3 c101 = at(column + i0.r + 1 + n * i0.g, row + i0.b + 1).rgb;
    vec3 c011 = at(column + i0.r + n * (i0.g + 1), row + i0.b + 1).rgb;
    vec3 c111 = at(column + i0.r + 1 + n * (i0.g + 1), row + i0.b + 1).rgb;
    vec3 c00 = mix(c000, c100, t.r);
    vec3 c10 = mix(c010, c110, t.r);
    vec3 c01 = mix(c001, c101, t.r);
    vec3 c11 = mix(c011, c111, t.r);
    return mix(mix(c00, c10, t.g), mix(c01, c11, t.g), t.b);
}

void main()
{
    vec2 s = vec2(dot(geomX.xyz, vec3(uv, 1.0)), dot(geomY.xyz, vec3(uv, 1.0)));
    if (s.x < 0.0 || s.y < 0.0 || s.x > 1.0 || s.y > 1.0) {
        fragColor = vec4(0.0);
        return;
    }
    vec4 texel = texture(source, s);
    vec3 p = texel.rgb;
    p = adjust(p, controls, flags, flags2.x > 0.5, wb0, wb1, wb2, rowShadows);
    if (flags2.y > 0.5)
        p = curves(p);
    if (flags2.z > 0.5)
        p = cubeLookup(p, 32, rowMixer, 0);
    int maskCount = int(misc.y + 0.5);
    if (maskCount > 0) {
        vec4 maskValues = texture(maskTexture, s);
        for (int i = 0; i < 4; ++i) {
            if (i >= maskCount)
                break;
            vec3 adjusted = adjust(p, masks[i].controls, masks[i].flags, masks[i].more.x > 0.5, masks[i].wb0, masks[i].wb1,
                                   masks[i].wb2, int(masks[i].more.w + 0.5));
            float a = maskValues[int(masks[i].more.z + 0.5)];
            if (masks[i].more.y > 0.5)
                a = 1.0 - a;
            p = toSrgb3(a * toLinear3(adjusted) + (1.0 - a) * toLinear3(p));
        }
    }
    int filterIndex = int(flags2.w + 0.5);
    if (filterIndex > 0)
        p = cubeLookup(p, 11, rowFilter, (filterIndex - 1) * 121);
    if (misc.x > 0.0) {
        vec2 pixel = s * misc.zw;
        float rho = length(pixel - 0.5 * misc.zw) / (0.5 * min(misc.z, misc.w));
        float position = clamp(rho, 0.0, 2.0) / 2.0 * 32.0;
        int index = min(31, int(position));
        float base = mix(at(index, rowVignette).r, at(index + 1, rowVignette).r, position - float(index));
        float factor = base <= 0.0 ? 0.0 : pow(base, misc.x);
        p = toSrgb3(toLinear3(p) * factor);
    }
    p = clamp(p, 0.0, 1.0);
    float alpha = texel.a * qt_Opacity;
    fragColor = vec4(p * alpha, alpha);
}
