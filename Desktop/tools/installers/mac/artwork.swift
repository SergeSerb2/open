// Draw the background of the disk image at both Finder scales, without opening
// a window or starting NSApplication.
import AppKit

let source = URL(fileURLWithPath: CommandLine.arguments[1])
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
