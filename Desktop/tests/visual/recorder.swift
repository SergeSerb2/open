// Records one screen region at the display's refresh rate, with lossless frames.
//
//   recorder OUT X Y W H SCALE MAX_SECONDS [PID ...]
//
// The recorder owns a solid backdrop under the region and a ticker strip along
// its bottom edge. The ticker shows a binary counter that advances once per
// display refresh, so a frame the capture missed is a skipped number. Windows
// that exist at start are left out of the picture unless a PID owns them. A
// window that opens later is kept, which is how a launch is recorded from
// before its first window.
//
// Output: frames.bin (LZ4 of the XOR with the previous frame), index.json.
import AppKit
import Compression
import QuartzCore
import ScreenCaptureKit

let tickerHeight = 12.0
let tickerBits = 16

/// Processes that own an application window on screen, by window number.
func owners() -> [Int: Int32] {
  let list = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]] ?? []
  var out: [Int: Int32] = [:]
  // Layer 20 and up is the system: Dock, menu bar, recording indicator.
  for w in list where 0..<20 ~= (w[kCGWindowLayer as String] as? Int ?? -1) {
    out[w[kCGWindowNumber as String] as! Int] = w[kCGWindowOwnerPID as String] as? Int32
  }
  return out
}

func note(_ text: String) {
  FileHandle.standardOutput.write((text + "\n").data(using: .utf8)!)
}

@MainActor final class Backdrop: NSObject {
  let window: NSWindow
  var cells: [CALayer] = []
  var count = 0
  var link: CADisplayLink?
  init(_ rect: CGRect) {
    let top = NSScreen.screens[0].frame.height
    window = NSWindow(
      contentRect: CGRect(x: rect.minX, y: top - rect.maxY, width: rect.width, height: rect.height),
      styleMask: .borderless, backing: .buffered, defer: false)
    super.init()
    window.isReleasedWhenClosed = false
    window.ignoresMouseEvents = true
    window.hasShadow = false
    // Below every normal window, so it can never cover the browser.
    window.level = NSWindow.Level(rawValue: NSWindow.Level.normal.rawValue - 1)
    window.animationBehavior = .none
    let root = CALayer()
    root.backgroundColor = CGColor(srgbRed: 40 / 255, green: 90 / 255, blue: 160 / 255, alpha: 1)
    window.contentView!.layer = root
    window.contentView!.wantsLayer = true
    for bit in 0..<tickerBits {
      let cell = CALayer()
      cell.frame = CGRect(x: Double(bit) * tickerHeight, y: 0, width: tickerHeight, height: tickerHeight)
      cell.backgroundColor = .black
      root.addSublayer(cell)
      cells.append(cell)
    }
    window.orderFrontRegardless()
    link = window.screen!.displayLink(target: self, selector: #selector(tick))
    link!.preferredFrameRateRange = CAFrameRateRange(
      minimum: Float(window.screen!.maximumFramesPerSecond),
      maximum: Float(window.screen!.maximumFramesPerSecond),
      preferred: Float(window.screen!.maximumFramesPerSecond))
    link!.add(to: .main, forMode: .common)
  }
  @objc func tick() {
    count += 1
    CATransaction.begin()
    CATransaction.setDisableActions(true)
    for (bit, cell) in cells.enumerated() {
      cell.backgroundColor = (count >> bit) & 1 == 1 ? .white : .black
    }
    CATransaction.commit()
  }
}

final class Sink: NSObject, SCStreamOutput, SCStreamDelegate, @unchecked Sendable {
  let queue = DispatchQueue(label: "capture", qos: .userInteractive)
  let encoder = DispatchQueue(label: "encode", qos: .userInitiated)
  let slots = DispatchSemaphore(value: 220)
  let width: Int, height: Int, size: Int
  let file: FileHandle
  var previous: UnsafeMutablePointer<UInt8>
  let packed: UnsafeMutablePointer<UInt8>
  let scratch: UnsafeMutablePointer<UInt8>
  var offset = 0
  var rows: [[String: Any]] = []
  var skipped: [String: Int] = [:]
  var stopped: String?
  init(_ url: URL, _ width: Int, _ height: Int) throws {
    self.width = width
    self.height = height
    size = width * height * 4
    previous = .allocate(capacity: size)
    previous.initialize(repeating: 0, count: size)
    packed = .allocate(capacity: size + 65536)
    scratch = .allocate(capacity: compression_encode_scratch_buffer_size(COMPRESSION_LZ4))
    FileManager.default.createFile(atPath: url.path, contents: nil)
    file = try FileHandle(forWritingTo: url)
  }
  func stream(_ stream: SCStream, didStopWithError error: Error) {
    queue.async { self.stopped = error.localizedDescription }
  }
  func stream(_ stream: SCStream, didOutputSampleBuffer sample: CMSampleBuffer, of type: SCStreamOutputType) {
    let arrived = mach_absolute_time()
    let info = (CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false)
      as? [[SCStreamFrameInfo: Any]])?.first
    let status = (info?[.status] as? Int).flatMap(SCFrameStatus.init(rawValue:))
    guard status == .complete, let image = sample.imageBuffer else {
      skipped["\(status.map { String($0.rawValue) } ?? "none")", default: 0] += 1
      return
    }
    let shown = info?[.displayTime] as? UInt64 ?? 0
    slots.wait()
    let frame = UnsafeMutablePointer<UInt8>.allocate(capacity: size)
    CVPixelBufferLockBaseAddress(image, .readOnly)
    let base = CVPixelBufferGetBaseAddress(image)!, stride = CVPixelBufferGetBytesPerRow(image)
    for y in 0..<height { memcpy(frame + y * width * 4, base + y * stride, width * 4) }
    CVPixelBufferUnlockBaseAddress(image, .readOnly)
    encoder.async { self.store(frame, shown, arrived) }
  }
  func store(_ frame: UnsafeMutablePointer<UInt8>, _ shown: UInt64, _ arrived: UInt64) {
    let words = size / 8
    previous.withMemoryRebound(to: UInt64.self, capacity: words) { old in
      frame.withMemoryRebound(to: UInt64.self, capacity: words) { new in
        for i in 0..<words { old[i] ^= new[i] }
      }
    }
    let length = compression_encode_buffer(packed, size + 65536, previous, size, scratch, COMPRESSION_LZ4)
    file.write(Data(bytesNoCopy: packed, count: length, deallocator: .none))
    rows.append(["offset": offset, "length": length, "display": shown, "arrived": arrived])
    offset += length
    previous.deallocate()
    previous = frame
    slots.signal()
  }
}

@main struct Recorder {
  @MainActor static func main() async throws {
    let a = CommandLine.arguments
    guard CGPreflightScreenCaptureAccess() else {
      note("no-permission")
      exit(3)
    }
    let out = URL(fileURLWithPath: a[1])
    let rect = CGRect(x: Double(a[2])!, y: Double(a[3])!, width: Double(a[4])!, height: Double(a[5])!)
    let scale = Double(a[6])!, limit = Double(a[7])!
    let keep = Set(a.dropFirst(8).map { pid_t($0)! } + [getpid()])
    NSApplication.shared.setActivationPolicy(.accessory)
    NSApplication.shared.finishLaunching()
    let backdrop = Backdrop(rect)
    try await Task.sleep(for: .milliseconds(150))

    let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
    guard let display = content.displays.first(where: { $0.frame.contains(rect) }) else {
      note("region-off-screen")
      exit(4)
    }
    // By window, not by application: ScreenCaptureKit matches applications by
    // bundle ID, so leaving out an installed Zen would also hide the test copy.
    let filter = SCContentFilter(
      display: display,
      excludingWindows: content.windows.filter { !keep.contains($0.owningApplication?.processID ?? 0) })
    let rate = NSScreen.screens[0].maximumFramesPerSecond
    let config = SCStreamConfiguration()
    config.sourceRect = rect.offsetBy(dx: -display.frame.minX, dy: -display.frame.minY)
    config.width = Int(rect.width * scale)
    config.height = Int(rect.height * scale)
    config.minimumFrameInterval = .zero
    config.queueDepth = 8
    config.showsCursor = false
    config.pixelFormat = kCVPixelFormatType_32BGRA
    config.colorSpaceName = CGColorSpace.sRGB
    let sink = try Sink(out.appendingPathComponent("frames.bin"), config.width, config.height)
    let stream = SCStream(filter: filter, configuration: config, delegate: sink)
    try stream.addStreamOutput(sink, type: .screen, sampleHandlerQueue: sink.queue)
    // Another application can open a window over the test, or take the focus.
    let known = Set(owners().keys)
    var opened = Set<Int32>(), front = Set<Int32>()
    try await stream.startCapture()
    try await Task.sleep(for: .milliseconds(200))
    note("ready")
    FileManager.default.createFile(atPath: out.appendingPathComponent("ready").path, contents: nil)

    let end = CACurrentMediaTime() + limit
    let stop = out.appendingPathComponent("stop").path
    while CACurrentMediaTime() < end, !FileManager.default.fileExists(atPath: stop) {
      opened.formUnion(owners().filter { !known.contains($0.key) }.values)
      if let pid = NSWorkspace.shared.frontmostApplication?.processIdentifier { front.insert(pid) }
      try await Task.sleep(for: .milliseconds(50))
    }
    try? await stream.stopCapture()
    sink.queue.sync {}
    sink.encoder.sync {}
    var base = mach_timebase_info_data_t()
    mach_timebase_info(&base)
    let receipt: [String: Any] = [
      "width": sink.width, "height": sink.height, "scale": scale, "refresh_hz": rate,
      "region": [rect.minX, rect.minY, rect.width, rect.height],
      "ticker": ["cell": tickerHeight * scale, "bits": tickerBits],
      "ns_per_tick": Double(base.numer) / Double(base.denom),
      "other_samples": sink.skipped, "stopped": sink.stopped as Any? ?? NSNull(),
      "opened_by": opened.map { Int($0) }, "front": front.map { Int($0) },
      "ended_by": FileManager.default.fileExists(atPath: stop) ? "stop" : "limit",
      "frames": sink.rows,
    ]
    try JSONSerialization.data(withJSONObject: receipt).write(to: out.appendingPathComponent("index.json"))
    backdrop.window.close()
    note("done \(sink.rows.count)")
  }
}
