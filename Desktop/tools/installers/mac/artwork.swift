// Draw at both Finder scales without opening a window or starting NSApplication.
import AppKit
import SwiftUI

// Match the system's continuous-corner silhouette. Otherwise IconServices
// presents the whole inset PNG on a second, gray tile in Finder and the Dock.
let source = URL(fileURLWithPath: CommandLine.arguments[1])
let iconset = URL(fileURLWithPath: CommandLine.arguments[3])
let canvas = CGRect(x: 0, y: 0, width: 1024, height: 1024)
let tile = RoundedRectangle(cornerRadius: 185.4, style: .continuous)
    .path(in: canvas.insetBy(dx: 100, dy: 100)).cgPath
for points in [16, 32, 128, 256, 512] {
    for scale in [1, 2] {
        let pixels = points * scale
        let png = source.deletingLastPathComponent()
            .appendingPathComponent("\(pixels).png")
        let input = try NSBitmapImageRep(data: Data(contentsOf: png))!
        precondition(input.pixelsWide == pixels && input.pixelsHigh == pixels)
        let rep = NSBitmapImageRep(
            bitmapDataPlanes: nil, pixelsWide: pixels, pixelsHigh: pixels,
            bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
            colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        let cg = NSGraphicsContext(bitmapImageRep: rep)!.cgContext
        cg.scaleBy(x: CGFloat(pixels) / 1024, y: CGFloat(pixels) / 1024)
        cg.addPath(tile)
        cg.clip()
        cg.setFillColor(CGColor(red: 0.13, green: 0.29, blue: 0.31, alpha: 1))
        cg.fill(canvas)
        // Fill the corners of the mask with the original tile's gradient.
        cg.interpolationQuality = .high
        cg.draw(input.cgImage!, in: canvas.insetBy(dx: -36, dy: -36))
        let suffix = scale == 1 ? "" : "@2x"
        let name = "icon_\(points)x\(points)\(suffix).png"
        try rep.representation(using: .png, properties: [:])!
            .write(to: iconset.appendingPathComponent(name))
    }
}

let output = URL(fileURLWithPath: CommandLine.arguments[2])
let dawn = try NSBitmapImageRep(data: Data(contentsOf: source))!
precondition(dawn.pixelsWide == 1440 && dawn.pixelsHigh == 920)
let size = NSSize(width: 720, height: 460)
let instruction = NSAttributedString(
    string: "Drag Open Desktop to Applications",
    attributes: [.font: NSFont.systemFont(ofSize: 23, weight: .semibold),
                 .foregroundColor: NSColor(red: 1, green: 0.98, blue: 0.88, alpha: 1)])
let reps = [1, 2].map { scale in
    let bitmap = NSBitmapImageRep(
        bitmapDataPlanes: nil, pixelsWide: 720 * scale, pixelsHigh: 460 * scale,
        bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
        colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.saveGraphicsState()
    defer { NSGraphicsContext.restoreGraphicsState() }
    let context = NSGraphicsContext(bitmapImageRep: bitmap)!
    NSGraphicsContext.current = context
    let cg = context.cgContext
    cg.scaleBy(x: CGFloat(scale), y: CGFloat(scale))
    cg.interpolationQuality = .high
    cg.draw(dawn.cgImage!, in: CGRect(origin: .zero, size: size))
    instruction.draw(at: NSPoint(x: (720 - instruction.size().width) / 2, y: 379))

    // Finder stores icon centers relative to the top of the window.
    cg.translateBy(x: 360, y: 460 - 185)
    cg.setLineWidth(5)
    cg.setLineCap(.round)
    cg.setLineJoin(.round)
    cg.setStrokeColor(CGColor(red: 1, green: 0.98, blue: 0.88, alpha: 1))
    cg.setShadow(offset: CGSize(width: 0, height: -1), blur: 5,
                 color: CGColor(gray: 0, alpha: 0.4))
    cg.move(to: CGPoint(x: -44, y: 0))
    cg.addLine(to: CGPoint(x: 44, y: 0))
    cg.move(to: CGPoint(x: 27, y: 17))
    cg.addLine(to: CGPoint(x: 44, y: 0))
    cg.addLine(to: CGPoint(x: 27, y: -17))
    cg.strokePath()
    bitmap.size = size
    return bitmap
}
let tiff = NSBitmapImageRep.tiffRepresentationOfImageReps(in: reps)!
try tiff.write(to: output)
let images = NSBitmapImageRep.imageReps(with: tiff)
precondition(images.map(\.pixelsWide) == [720, 1440] && images.allSatisfy { $0.size == size })
