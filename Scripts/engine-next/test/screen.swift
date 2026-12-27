// The main display's mode, and the windows of some processes: screen [pid]...
// First line: the mode in points and in pixels, its refresh rate, and the
// level of the shield a program that captures the displays puts up (a window
// above it is drawn over the capture). Then one line per window on screen, tab
// separated: window id, x, y, width, height (points), window level.

import CoreGraphics
import Foundation

let display = CGMainDisplayID()
if let mode = CGDisplayCopyDisplayMode(display) {
    print("display \(mode.width)x\(mode.height) points, \(mode.pixelWidth)x\(mode.pixelHeight) pixels,",
          "\(Int(mode.refreshRate.rounded())) Hz, shield level \(CGShieldingWindowLevel())")
}

let pids = Set(CommandLine.arguments.dropFirst().compactMap { Int($0) })
let all = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] ?? []
for window in all {
    guard let pid = window[kCGWindowOwnerPID as String] as? Int, pids.contains(pid),
          let id = window[kCGWindowNumber as String] as? Int,
          let bounds = window[kCGWindowBounds as String] as? [String: Double] else { continue }
    let level = window[kCGWindowLayer as String] as? Int ?? 0
    print(id, Int(bounds["X"] ?? 0), Int(bounds["Y"] ?? 0), Int(bounds["Width"] ?? 0), Int(bounds["Height"] ?? 0),
          level, separator: "\t")
}
