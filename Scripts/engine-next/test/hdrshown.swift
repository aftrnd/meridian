// What the screen shows in the middle of each of the eight fields of hdr.c, in linear light: 1 is normal white.
import ScreenCaptureKit
import CoreImage
import AppKit
@main struct M { static func main() async throws {
  let c = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
  guard let d = c.displays.first(where: { $0.displayID == CGMainDisplayID() }) else { return }
  let conf = SCStreamConfiguration(); conf.width = 2560; conf.height = 1440; conf.showsCursor = false
  if #available(macOS 15.0, *) { conf.captureDynamicRange = .hdrLocalDisplay }
  conf.pixelFormat = kCVPixelFormatType_64RGBAHalf; conf.colorSpaceName = CGColorSpace.extendedLinearSRGB
  let im = try await SCScreenshotManager.captureImage(contentFilter: SCContentFilter(display: d, excludingWindows: []), configuration: conf)
  let s = Double(CommandLine.arguments.dropFirst().first ?? "2")!
  let ctx = CIContext(options: [.workingColorSpace: CGColorSpace(name: CGColorSpace.extendedLinearSRGB)!, .workingFormat: CIFormat.RGBAf])
  let ci = CIImage(cgImage: im); var out: [String] = []
  for i in 0..<8 { let x = (200 + Double(i) * 200 + 100) / s, y = (200 + 200) / s; var p = [Float](repeating: 0, count: 4)
    ctx.render(ci, toBitmap: &p, rowBytes: 16, bounds: CGRect(x: x, y: Double(im.height) - y, width: 1, height: 1), format: .RGBAf, colorSpace: CGColorSpace(name: CGColorSpace.extendedLinearSRGB)!)
    out.append(String(format: "%.3f", p[0])) }
  let n = NSScreen.main!; print("shown:", out.joined(separator: "  "), String(format: " range now %.2f of %.2f", n.maximumExtendedDynamicRangeColorComponentValue, n.maximumPotentialExtendedDynamicRangeColorComponentValue))
} }
