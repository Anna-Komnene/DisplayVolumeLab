// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Original Display Volume Lab artwork. Generate with
// swift Tools/MakeIcon.swift /path/to/AppIcon.icns
// Pass an .iconset directory instead to inspect the individual PNGs.
import AppKit

private let space = CGColorSpace(name: CGColorSpace.sRGB)!

private func ink(_ value: UInt32, _ alpha: CGFloat = 1) -> CGColor {
    let channels = [16, 8, 0].map { CGFloat((value >> $0) & 255) / 255 }
    return CGColor(colorSpace: space, components: channels + [alpha])!
}

private func rect(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, _ r: CGFloat) -> CGPath {
    CGPath(roundedRect: CGRect(x: x, y: y, width: w, height: h),
           cornerWidth: r, cornerHeight: r, transform: nil)
}

private func artwork(_ size: Int) -> Data {
    let canvas = CGContext(data: nil, width: size, height: size, bitsPerComponent: 8,
                           bytesPerRow: 0, space: space,
                           bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    let scale = CGFloat(size) / 1024
    canvas.scaleBy(x: scale, y: scale)
    let small = size <= 32
    let tiny = size == 16

    func fill(_ shape: CGPath, _ color: CGColor) {
        canvas.addPath(shape)
        canvas.setFillColor(color)
        canvas.fillPath()
    }
    func wash(_ shape: CGPath, _ colors: [CGColor], from: CGPoint, to: CGPoint) {
        canvas.saveGState()
        canvas.addPath(shape)
        canvas.clip()
        canvas.drawLinearGradient(CGGradient(colorsSpace: space, colors: colors as CFArray,
                                             locations: nil)!, start: from, end: to,
                                  options: [.drawsBeforeStartLocation, .drawsAfterEndLocation])
        canvas.restoreGState()
    }
    func shadow(_ offset: CGFloat, _ blur: CGFloat, _ opacity: CGFloat) {
        // Core Graphics shadow dimensions are specified in device pixels.
        canvas.setShadow(offset: CGSize(width: 0, height: -offset * scale), blur: blur * scale,
                         color: ink(0x09193F, opacity))
    }

    let plate = small ? rect(64, 64, 896, 896, 208) : rect(100, 100, 824, 824, 184)
    if !small {
        canvas.saveGState()
        shadow(17, 34, 0.27)
        fill(plate, ink(0x183886))
        canvas.restoreGState()
    }
    wash(plate, [ink(0x6356ED), ink(0x2647BC), ink(0x009EAD)],
         from: CGPoint(x: 245, y: 905), to: CGPoint(x: 795, y: 109))
    if !small {
        canvas.saveGState()
        canvas.addPath(plate)
        canvas.clip()
        let glow = CGGradient(colorsSpace: space, colors: [ink(0x86FDE3, 0.26),
                              ink(0x86FDE3, 0)] as CFArray, locations: nil)!
        let center = CGPoint(x: 890, y: 270)
        canvas.drawRadialGradient(glow, startCenter: center, startRadius: 0,
                                  endCenter: center, endRadius: 537, options: [])
        wash(plate.copy(strokingWithWidth: 10, lineCap: .round, lineJoin: .round, miterLimit: 1),
             [ink(0xFFFFFF, 0.43), ink(0xFFFFFF, 0.07), ink(0x002756, 0.16)],
             from: CGPoint(x: 512, y: 924), to: CGPoint(x: 512, y: 100))
        canvas.restoreGState()
    }

    // Use wider outlines and a whole-pixel baseline on small Finder icons.
    let body = tiny ? rect(128, 320, 768, 512, 110) :
        small ? rect(192, 352, 640, 448, 86) : rect(206, 352, 612, 410, 76)
    let screen = tiny ? rect(192, 384, 640, 384, 48) :
        small ? rect(256, 416, 512, 320, 32) : rect(254, 400, 516, 314, 32)
    let foot = tiny ? rect(320, 192, 384, 64, 32) :
        small ? rect(384, 224, 256, 64, 32) : rect(380, 250, 264, 46, 23)
    let stem = tiny ? rect(448, 224, 128, 128, 0) :
        small ? rect(480, 256, 64, 128, 0) : rect(478, 278, 68, 100, 0)

    wash(screen, [ink(0x0E175A, 0.32), ink(0x091C60, 0.09)],
         from: CGPoint(x: 512, y: 715), to: CGPoint(x: 512, y: 400))
    canvas.saveGState()
    if !small { shadow(10, 16, 0.33) }
    canvas.beginTransparencyLayer(auxiliaryInfo: nil)
    wash(stem, [ink(0xBBD4F9), ink(0xF5FDFF)],
         from: CGPoint(x: 512, y: 352), to: CGPoint(x: 512, y: 285))
    fill(foot, ink(0xF0FAFF))
    canvas.addPath(body)
    canvas.addPath(screen)
    canvas.clip(using: .evenOdd)
    wash(body, [ink(0xFFFFFF), ink(0xE5F6FF)],
         from: CGPoint(x: 512, y: 762), to: CGPoint(x: 512, y: 352))
    canvas.endTransparencyLayer()
    canvas.restoreGState()

    let heights: [CGFloat] = tiny ? [128, 256, 320, 192, 128] :
        small ? [96, 192, 256, 160, 96] : [100, 188, 248, 154, 88]
    let width: CGFloat = tiny ? 78 : small ? 64 : 46
    let spacing: CGFloat = tiny ? 122 : small ? 96 : 88
    let middle: CGFloat = small ? 576 : 557
    for (i, height) in heights.enumerated() {
        let x = 512 + CGFloat(i - 2) * spacing
        let bar = rect(x - width / 2, middle - height / 2, width, height, width / 2)
        wash(bar, [ink(0xFAFFFF), ink(0x8DFFDE)],
             from: CGPoint(x: x, y: middle + 109), to: CGPoint(x: x, y: middle - 80))
    }
    let image = NSBitmapImageRep(cgImage: canvas.makeImage()!)
    return image.representation(using: .png, properties: [:])!
}

// An ICNS chunk includes its own 8-byte header in its big-endian length.
private func chunk(_ type: String, _ data: Data) -> Data {
    var result = Data(type.utf8)
    withUnsafeBytes(of: UInt32(8 + data.count).bigEndian) { result.append(contentsOf: $0) }
    result.append(data)
    return result
}

guard CommandLine.arguments.count == 2,
      ["icns", "iconset"].contains(URL(fileURLWithPath: CommandLine.arguments[1]).pathExtension) else {
    FileHandle.standardError.write(Data("Usage: swift Tools/MakeIcon.swift AppIcon.icns|AppIcon.iconset\n".utf8))
    exit(64)
}
let destination = URL(fileURLWithPath: CommandLine.arguments[1])
let folder = destination.pathExtension == "iconset"
if folder { try FileManager.default.createDirectory(at: destination, withIntermediateDirectories: true) }
let formats = [(16, "ic04", "ic11"), (32, "ic05", "ic12"), (128, "ic07", "ic13"),
               (256, "ic08", "ic14"), (512, "ic09", "ic10")]
var package = Data()
for (points, regular, retina) in formats {
    for (scale, type) in [(1, regular), (2, retina)] {
        let png = artwork(points * scale)
        if folder {
            let suffix = scale == 1 ? "" : "@2x"
            let name = "icon_\(points)x\(points)\(suffix).png"
            try png.write(to: destination.appendingPathComponent(name), options: .atomic)
        } else {
            package.append(chunk(type, png))
        }
    }
}
if !folder { try chunk("icns", package).write(to: destination, options: .atomic) }
