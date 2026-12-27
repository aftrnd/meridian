// The windows of some processes: windows <pid>...
// One line each, tab separated: window id, width, height, title. Only windows
// on screen, the largest first.

import CoreGraphics
import Foundation

let pids = Set(CommandLine.arguments.dropFirst().compactMap { Int($0) })
let all = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] ?? []

var found: [(id: Int, width: Int, height: Int, title: String)] = []
for window in all {
    guard let pid = window[kCGWindowOwnerPID as String] as? Int, pids.contains(pid),
          let id = window[kCGWindowNumber as String] as? Int,
          let bounds = window[kCGWindowBounds as String] as? [String: Double] else { continue }
    found.append((id, Int(bounds["Width"] ?? 0), Int(bounds["Height"] ?? 0), window[kCGWindowName as String] as? String ?? ""))
}
for window in found.sorted(by: { $0.width * $0.height > $1.width * $1.height }) {
    print(window.id, window.width, window.height, window.title, separator: "\t")
}
