// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

import CoreGraphics
import Foundation

/// The input pictures of the golden renders, drawn from code so they are free of rights and the same on every run:
/// a colour chart (flat patches: every point-wise formula), a landscape (sky, sun, hills, a house, a face: tones, the sky
/// mask, sharpness, vignette, geometry) and the landscape with sensor-like noise (noise reduction).
enum TestImages {
    static let width = 384
    static let height = 256

    /// RGB bytes, row by row from the top.
    struct Picture {
        var width: Int
        var height: Int
        var rgb: [UInt8]
    }

    static func all() -> [String: Picture] {
        let scene = scene()
        return ["chart": chart(), "scene": scene, "noisy": noisy(scene)]
    }

    // MARK: Chart

    static func chart() -> Picture {
        let patch = 16
        let columns = width / patch  // 24
        let rows = height / patch  // 16
        var rgb = [UInt8](repeating: 0, count: width * height * 3)
        func colour(column: Int, row: Int) -> (Double, Double, Double) {
            switch row {
            case 0..<10:
                // 24 hues × (saturation, lightness) pairs: vivid, pastel, dark, muted, near-white, near-black…
                let pairs: [(Double, Double)] = [
                    (1, 0.5), (0.8, 0.65), (0.6, 0.3), (0.35, 0.5), (0.9, 0.82), (0.7, 0.15), (0.2, 0.7), (1, 0.4), (0.5, 0.9),
                    (0.12, 0.35),
                ]
                let (s, l) = pairs[row]
                return hsl(Double(column) * 15, s, l)
            case 10, 11:
                // A grey ramp in 48 steps over two rows.
                let step = (row - 10) * columns + column
                let v = Double(step) / 47
                return (v, v, v)
            case 12:
                // Skin tones, light to dark, and a few saturated primaries beyond the usual range.
                let skins: [(Double, Double, Double)] = [
                    (0.98, 0.87, 0.78), (0.95, 0.8, 0.69), (0.89, 0.72, 0.6), (0.82, 0.62, 0.5), (0.75, 0.55, 0.42),
                    (0.66, 0.46, 0.33), (0.55, 0.37, 0.26), (0.45, 0.3, 0.21), (0.36, 0.24, 0.17), (0.27, 0.18, 0.13),
                    (0.85, 0.65, 0.55), (0.72, 0.5, 0.45),
                ]
                let primaries: [(Double, Double, Double)] = [
                    (1, 0, 0), (0, 1, 0), (0, 0, 1), (1, 1, 0), (0, 1, 1), (1, 0, 1), (1, 1, 1), (0, 0, 0), (0.5, 0.5, 0.5),
                    (0.18, 0.18, 0.18), (0.9, 0.9, 0.9), (0.03, 0.03, 0.03),
                ]
                return column < skins.count ? skins[column] : primaries[column - skins.count]
            case 13:
                // A Macbeth-like chart's colours (approximate sRGB), twice.
                let macbeth: [(Double, Double, Double)] = [
                    (0.45, 0.32, 0.27), (0.76, 0.59, 0.51), (0.38, 0.48, 0.61), (0.35, 0.42, 0.26), (0.51, 0.5, 0.69),
                    (0.4, 0.74, 0.67), (0.84, 0.49, 0.18), (0.31, 0.36, 0.65), (0.76, 0.33, 0.38), (0.36, 0.24, 0.42),
                    (0.62, 0.74, 0.25), (0.88, 0.64, 0.18), (0.22, 0.24, 0.59), (0.27, 0.58, 0.29), (0.69, 0.21, 0.24),
                    (0.93, 0.78, 0.12), (0.73, 0.33, 0.58), (0, 0.52, 0.63), (0.95, 0.95, 0.94), (0.78, 0.79, 0.79),
                    (0.63, 0.63, 0.63), (0.48, 0.48, 0.47), (0.33, 0.33, 0.33), (0.2, 0.2, 0.2),
                ]
                return macbeth[column]
            default:
                // Two rows of hue sweeps at medium saturation and two lightnesses, half a step shifted.
                let l = row == 14 ? 0.6 : 0.42
                return hsl(Double(column) * 15 + 7.5, 0.55, l)
            }
        }
        for row in 0..<rows {
            for column in 0..<columns {
                let (r, g, b) = colour(column: column, row: row)
                for y in row * patch..<(row + 1) * patch {
                    for x in column * patch..<(column + 1) * patch {
                        let i = (y * width + x) * 3
                        rgb[i] = byte(r)
                        rgb[i + 1] = byte(g)
                        rgb[i + 2] = byte(b)
                    }
                }
            }
        }
        return Picture(width: width, height: height, rgb: rgb)
    }

    // MARK: Scene

    static func scene() -> Picture {
        var rgb = [UInt8](repeating: 0, count: width * height * 3)
        let w = Double(width)
        let h = Double(height)
        for y in 0..<height {
            for x in 0..<width {
                let u = Double(x) / w
                let v = Double(y) / h
                var c: (Double, Double, Double)
                let ridge = 0.5 + 0.06 * sin(u * 9 + 1) + 0.04 * sin(u * 23) + 0.02 * (fbm(u * 8, 3.1) - 0.5)
                let meadowLine = 0.66 + 0.03 * sin(u * 5 + 2)
                if v < ridge {
                    // Sky: deep blue at the top, pale towards the horizon, soft clouds, a sun near the top right.
                    let t = v / ridge
                    c = mix((0.16, 0.36, 0.78), (0.72, 0.84, 0.95), pow(t, 1.4))
                    let cloud = smooth(0.55, 0.8, fbm(u * 4, v * 7 + 11))
                    c = mix(c, (0.96, 0.96, 0.97), cloud * 0.75 * (1 - t * 0.5))
                    let sun = hypot(u - 0.8, (v - 0.14) * h / w)
                    c = mix(c, (1, 0.98, 0.9), smooth(0.07, 0.035, sun))
                    c = mix(c, (1, 1, 1), smooth(0.035, 0.03, sun))
                } else if v < meadowLine {
                    // Hills: blue-green with some texture, darker on one side.
                    let shade = 0.75 + 0.25 * sin(u * 14 + v * 20)
                    let tex = fbm(u * 30, v * 30) - 0.5
                    c = (0.22 * shade + tex * 0.05, 0.36 * shade + tex * 0.06, 0.33 * shade + tex * 0.04)
                } else {
                    // Meadow: green grass texture getting brighter towards the front, a path.
                    let tex = fbm(u * 60, v * 90 + 5) - 0.5
                    let depth = (v - meadowLine) / (1 - meadowLine)
                    c = (0.25 + 0.1 * depth + tex * 0.18, 0.45 + 0.15 * depth + tex * 0.22, 0.12 + tex * 0.08)
                    let path = abs(u - (0.35 + 0.25 * depth * depth))
                    c = mix(c, (0.62 + tex * 0.1, 0.52 + tex * 0.1, 0.38), smooth(0.03 + 0.08 * depth, 0.02 + 0.06 * depth, path))
                }
                // A red house with a dark doorway and a white window on the hill.
                if u > 0.12 && u < 0.27 && v > 0.52 && v < 0.7 {
                    c = (0.72, 0.16, 0.12)
                    if u > 0.17 && u < 0.21 && v > 0.6 { c = (0.08, 0.06, 0.05) }
                    if u > 0.225 && u < 0.255 && v > 0.56 && v < 0.62 { c = (0.95, 0.95, 0.9) }
                }
                if v > 0.43 && v <= 0.52 && abs(u - 0.195) < (v - 0.43) * 0.95 {
                    c = (0.3, 0.22, 0.2)
                }
                // A tree: a dark trunk and a deep green crown with shadowed parts.
                if abs(u - 0.62) < 0.012 && v > 0.55 && v < 0.8 { c = (0.2, 0.13, 0.08) }
                let crown = hypot((u - 0.62) * w / h, v - 0.5)
                if crown < 0.13 {
                    let leaf = fbm(u * 50, v * 50 + 3)
                    c = (0.06 + leaf * 0.12, 0.18 + leaf * 0.2, 0.05 + leaf * 0.06)
                }
                // A face: skin tones with hair above, at the right.
                let face = hypot((u - 0.88) * w / h / 0.75, v - 0.72)
                if face < 0.09 {
                    let light = 1 - 0.25 * max(0, (u - 0.88) * 10)
                    c = (0.88 * light, 0.66 * light, 0.54 * light)
                    if v < 0.66 { c = (0.25, 0.16, 0.1) }
                }
                let i = (y * width + x) * 3
                rgb[i] = byte(c.0)
                rgb[i + 1] = byte(c.1)
                rgb[i + 2] = byte(c.2)
            }
        }
        return Picture(width: width, height: height, rgb: rgb)
    }

    /// The scene with grain in brightness (σ ≈ 4/255) and blotches of colour (σ ≈ 6/255, a few pixels wide).
    static func noisy(_ scene: Picture) -> Picture {
        var out = scene
        var state: UInt64 = 0x9E37_79B9_7F4A_7C15
        func gaussian() -> Double {
            // Box–Muller on a xorshift generator.
            func uniform() -> Double {
                state ^= state << 13
                state ^= state >> 7
                state ^= state << 17
                return (Double(state >> 11) + 0.5) / Double(1 << 53)
            }
            return sqrt(-2 * log(uniform())) * cos(2 * .pi * uniform())
        }
        // Low-resolution colour noise, scaled up bilinearly.
        let cw = scene.width / 4 + 2
        let ch = scene.height / 4 + 2
        var chroma = [Double](repeating: 0, count: cw * ch * 2)
        for i in chroma.indices { chroma[i] = gaussian() * 6 / 255 }
        for y in 0..<scene.height {
            for x in 0..<scene.width {
                let fx = Double(x) / 4
                let fy = Double(y) / 4
                let x0 = Int(fx)
                let y0 = Int(fy)
                let tx = fx - Double(x0)
                let ty = fy - Double(y0)
                func at(_ cx: Int, _ cy: Int, _ k: Int) -> Double { chroma[(cy * cw + cx) * 2 + k] }
                func bilinear(_ k: Int) -> Double {
                    (at(x0, y0, k) * (1 - tx) + at(x0 + 1, y0, k) * tx) * (1 - ty)
                        + (at(x0, y0 + 1, k) * (1 - tx) + at(x0 + 1, y0 + 1, k) * tx) * ty
                }
                let a = bilinear(0)
                let b = bilinear(1)
                let grain = gaussian() * 4 / 255
                let i = (y * scene.width + x) * 3
                let r = Double(scene.rgb[i]) / 255 + grain + a
                let g = Double(scene.rgb[i + 1]) / 255 + grain - 0.5 * a - 0.3 * b
                let bl = Double(scene.rgb[i + 2]) / 255 + grain + b
                out.rgb[i] = byte(r)
                out.rgb[i + 1] = byte(g)
                out.rgb[i + 2] = byte(bl)
            }
        }
        return out
    }

    // MARK: Helpers

    static func byte(_ v: Double) -> UInt8 { UInt8(max(0, min(255, (v * 255).rounded()))) }

    static func mix(_ a: (Double, Double, Double), _ b: (Double, Double, Double), _ t: Double) -> (Double, Double, Double) {
        let t = max(0, min(1, t))
        return (a.0 + (b.0 - a.0) * t, a.1 + (b.1 - a.1) * t, a.2 + (b.2 - a.2) * t)
    }

    /// 0 at `edge0`, 1 at `edge1` (either order), smooth in between.
    static func smooth(_ edge0: Double, _ edge1: Double, _ x: Double) -> Double {
        let t = max(0, min(1, (x - edge0) / (edge1 - edge0)))
        return t * t * (3 - 2 * t)
    }

    static func hsl(_ hue: Double, _ s: Double, _ l: Double) -> (Double, Double, Double) {
        let c = (1 - abs(2 * l - 1)) * s
        let hp = hue.truncatingRemainder(dividingBy: 360) / 60
        let x = c * (1 - abs(hp.truncatingRemainder(dividingBy: 2) - 1))
        let (r, g, b): (Double, Double, Double) =
            switch hp {
            case 0..<1: (c, x, 0)
            case 1..<2: (x, c, 0)
            case 2..<3: (0, c, x)
            case 3..<4: (0, x, c)
            case 4..<5: (x, 0, c)
            default: (c, 0, x)
            }
        let m = l - c / 2
        return (r + m, g + m, b + m)
    }

    /// Deterministic value noise.
    static func hash(_ x: Int, _ y: Int) -> Double {
        var h = UInt32(truncatingIfNeeded: x &* 374_761_393 &+ y &* 668_265_263)
        h = (h ^ (h >> 13)) &* 1_274_126_177
        h ^= h >> 16
        return Double(h) / Double(UInt32.max)
    }

    static func noise(_ x: Double, _ y: Double) -> Double {
        let xi = Int(floor(x))
        let yi = Int(floor(y))
        let tx = x - floor(x)
        let ty = y - floor(y)
        let sx = tx * tx * (3 - 2 * tx)
        let sy = ty * ty * (3 - 2 * ty)
        let a = hash(xi, yi) + (hash(xi + 1, yi) - hash(xi, yi)) * sx
        let b = hash(xi, yi + 1) + (hash(xi + 1, yi + 1) - hash(xi, yi + 1)) * sx
        return a + (b - a) * sy
    }

    static func fbm(_ x: Double, _ y: Double) -> Double {
        var sum = 0.0
        var amplitude = 0.5
        var frequency = 1.0
        for _ in 0..<4 {
            sum += noise(x * frequency, y * frequency) * amplitude
            amplitude *= 0.5
            frequency *= 2
        }
        return sum / 0.9375
    }
}
