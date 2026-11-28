// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Golden renders for the desktop app's edit renderers (SPEC §7.3): the test pictures × recipes of
// tests/fixtures/edit-golden/cases.json rendered with the Apple app's own renderer (PhotosMedia's EditRendering, Core
// Image), written as 8-bit sRGB PNGs next to the cases. tests/test_editgolden.cpp compares the desktop renderers to them.
//
//   swift run -c release golden-renders <fixtures>            inputs + every case
//   swift run -c release golden-renders <fixtures> <name>…    only these cases
//   swift run -c release golden-renders probe <in.png> <recipe.json> <out.png>   one render, 16-bit PNG (for tuning)

import CoreGraphics
import CoreImage
import Foundation
import ImageIO
import PhotosMedia
import UniformTypeIdentifiers

let srgb = CGColorSpace(name: CGColorSpace.sRGB)!

func fail(_ message: String) -> Never {
    FileHandle.standardError.write(Data((message + "\n").utf8))
    exit(1)
}

func cgImage(_ picture: TestImages.Picture) -> CGImage {
    var rgba = [UInt8](repeating: 255, count: picture.width * picture.height * 4)
    for i in 0..<picture.width * picture.height {
        rgba[i * 4] = picture.rgb[i * 3]
        rgba[i * 4 + 1] = picture.rgb[i * 3 + 1]
        rgba[i * 4 + 2] = picture.rgb[i * 3 + 2]
    }
    let provider = CGDataProvider(data: Data(rgba) as CFData)!
    return CGImage(
        width: picture.width, height: picture.height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: picture.width * 4,
        space: srgb, bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue), provider: provider, decode: nil,
        shouldInterpolate: false, intent: .defaultIntent)!
}

func load(_ url: URL) -> CGImage {
    guard let source = CGImageSourceCreateWithURL(url as CFURL, nil), let image = CGImageSourceCreateImageAtIndex(source, 0, nil)
    else { fail("cannot read \(url.path)") }
    return image
}

func write(_ image: CGImage, to url: URL) {
    guard let destination = CGImageDestinationCreateWithURL(url as CFURL, UTType.png.identifier as CFString, 1, nil) else {
        fail("cannot write \(url.path)")
    }
    CGImageDestinationAddImage(destination, image, nil)
    guard CGImageDestinationFinalize(destination) else { fail("cannot write \(url.path)") }
}

/// An 8-bit RGB copy without alpha (smaller PNGs; the renders are opaque).
func opaque8(_ image: CGImage) -> CGImage {
    let context = CGContext(
        data: nil, width: image.width, height: image.height, bitsPerComponent: 8, bytesPerRow: image.width * 4, space: srgb,
        bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
    context.draw(image, in: CGRect(x: 0, y: 0, width: image.width, height: image.height))
    return context.makeImage()!
}

func recipe(from object: Any) -> EditRecipe {
    var json = object as? [String: Any] ?? [:]
    json["format"] = json["format"] ?? "nextcloud-photos-edit"
    json["version"] = json["version"] ?? 2
    json["updatedAt"] = json["updatedAt"] ?? "2026-11-28T00:00:00Z"
    guard let data = try? JSONSerialization.data(withJSONObject: json), let recipe = try? EditRecipe.decode(data) else {
        fail("not a recipe: \(object)")
    }
    return recipe
}

/// The Apple app's rendition of a picture: exactly what its grid and viewer show (EditRendering.rendition).
func render(_ recipe: EditRecipe, on input: CGImage) -> CGImage {
    guard let output = EditRendering.rendition(of: input, recipe: recipe, maxPixelSize: 100_000) else { fail("render failed") }
    return output
}

/// The same render as 16 bits per channel, for measuring the Core Image filters precisely.
func render16(_ recipe: EditRecipe, on input: CGImage) -> CGImage {
    let output = EditRendering.apply(recipe, to: CIImage(cgImage: input))
    guard let image = PhotoEditor.context.createCGImage(output, from: output.extent.integral, format: .RGBA16, colorSpace: srgb)
    else { fail("render failed") }
    return image
}

let arguments = Array(CommandLine.arguments.dropFirst())
guard let first = arguments.first else {
    fail("usage: golden-renders <fixtures> [case…] | probe <in.png> <recipe.json> <out.png>")
}

if first == "sample" {
    // Development aid for tuning: {"recipe": {…}, "colors": [[r, g, b], …]} on stdin (sRGB 0…1); prints the rendered
    // colours (floats, sRGB). Each colour is an 8 × 8 patch; its centre is read.
    let data = FileHandle.standardInput.readDataToEndOfFile()
    guard let request = try JSONSerialization.jsonObject(with: data) as? [String: Any], let colors = request["colors"] as? [[Double]]
    else { fail("bad request") }
    let patch = 8
    let perRow = 64
    let rows = (colors.count + perRow - 1) / perRow
    let width = perRow * patch
    let height = max(1, rows) * patch
    var floats = [Float](repeating: 1, count: width * height * 4)
    for (index, color) in colors.enumerated() {
        let px = (index % perRow) * patch
        let py = (index / perRow) * patch
        for y in py..<py + patch {
            for x in px..<px + patch {
                for c in 0..<3 { floats[(y * width + x) * 4 + c] = Float(color[c]) }
            }
        }
    }
    let input = CIImage(
        bitmapData: Data(bytes: floats, count: floats.count * 4), bytesPerRow: width * 16,
        size: CGSize(width: width, height: height), format: .RGBAf, colorSpace: srgb)
    let output = EditRendering.apply(recipe(from: request["recipe"] ?? [:]), to: input)
    var result = [Float](repeating: 0, count: width * height * 4)
    PhotoEditor.context.render(
        output, toBitmap: &result, rowBytes: width * 16, bounds: CGRect(x: 0, y: 0, width: width, height: height), format: .RGBAf,
        colorSpace: srgb)
    var lines: [String] = []
    for index in colors.indices {
        let x = (index % perRow) * patch + patch / 2
        let y = (index / perRow) * patch + patch / 2
        let i = (y * width + x) * 4
        lines.append(String(format: "%.5f %.5f %.5f", result[i], result[i + 1], result[i + 2]))
    }
    print(lines.joined(separator: "\n"))
    exit(0)
}

if first == "auto" {
    // Development aid: the filters and parameters Core Image's auto-enhance picks for a picture.
    guard arguments.count == 2 else { fail("usage: golden-renders auto <in.png>") }
    let image = CIImage(cgImage: load(URL(fileURLWithPath: arguments[1])))
    for filter in image.autoAdjustmentFilters() {
        print(filter.name)
        for key in filter.inputKeys where key != kCIInputImageKey { print("  \(key) = \(filter.value(forKey: key) ?? "nil")") }
    }
    exit(0)
}

if first == "probe" {
    guard arguments.count == 4 else { fail("usage: golden-renders probe <in.png> <recipe.json> <out.png>") }
    let input = load(URL(fileURLWithPath: arguments[1]))
    let data = try Data(contentsOf: URL(fileURLWithPath: arguments[2]))
    let object = try JSONSerialization.jsonObject(with: data)
    let out = URL(fileURLWithPath: arguments[3])
    if out.pathExtension == "f32" {
        // Raw floats (RGBA, sRGB, rows from the top) after an ASCII "width height\n" line, for analysis scripts.
        let output = EditRendering.apply(recipe(from: object), to: CIImage(cgImage: input))
        let extent = output.extent.integral
        var floats = [Float](repeating: 0, count: Int(extent.width * extent.height) * 4)
        PhotoEditor.context.render(
            output, toBitmap: &floats, rowBytes: Int(extent.width) * 16, bounds: extent, format: .RGBAf, colorSpace: srgb)
        var data = Data("\(Int(extent.width)) \(Int(extent.height))\n".utf8)
        floats.withUnsafeBufferPointer { data.append(Data(buffer: $0)) }
        try data.write(to: out)
    } else {
        write(render16(recipe(from: object), on: input), to: out)
    }
    exit(0)
}

let fixtures = URL(fileURLWithPath: first, isDirectory: true)
let only = Set(arguments.dropFirst())
let inputs = fixtures.appending(path: "input", directoryHint: .isDirectory)
let outputs = fixtures.appending(path: "apple", directoryHint: .isDirectory)
try FileManager.default.createDirectory(at: inputs, withIntermediateDirectories: true)
try FileManager.default.createDirectory(at: outputs, withIntermediateDirectories: true)

var pictures: [String: CGImage] = [:]
for (name, picture) in TestImages.all() {
    let image = cgImage(picture)
    write(image, to: inputs.appending(path: "\(name).png"))
    // Read back what was written, so the render starts from exactly the bytes the desktop test reads.
    pictures[name] = load(inputs.appending(path: "\(name).png"))
}

let casesData = try Data(contentsOf: fixtures.appending(path: "cases.json"))
guard let root = try JSONSerialization.jsonObject(with: casesData) as? [String: Any], let cases = root["cases"] as? [[String: Any]]
else { fail("cases.json has no cases") }

var count = 0
for entry in cases {
    guard let name = entry["name"] as? String, let imageName = entry["image"] as? String else { fail("a case without name/image") }
    if !only.isEmpty && !only.contains(name) { continue }
    guard let input = pictures[imageName] else { fail("\(name): no picture \(imageName)") }
    let output = render(recipe(from: entry["recipe"] ?? [:]), on: input)
    write(opaque8(output), to: outputs.appending(path: "\(name).png"))
    count += 1
}
print("\(count) golden renders written to \(outputs.path)")
