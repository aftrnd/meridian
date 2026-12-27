// Where the windows of some processes are: placed <pid>...
// One line per window, shown or not, tab separated: window id, x, y, width,
// height (points), then "on" when any part of it lies on a display and "off"
// when none does.

import CoreGraphics
import Foundation

let pids = Set(CommandLine.arguments.dropFirst().compactMap { Int($0) })

var count: UInt32 = 0
CGGetActiveDisplayList(0, nil, &count)
var displays = [CGDirectDisplayID](repeating: 0, count: Int(count))
CGGetActiveDisplayList(count, &displays, &count)
let screens = displays.map { CGDisplayBounds($0) }

let all = CGWindowListCopyWindowInfo([.optionAll], kCGNullWindowID) as? [[String: Any]] ?? []
for window in all {
    guard let pid = window[kCGWindowOwnerPID as String] as? Int, pids.contains(pid),
          let id = window[kCGWindowNumber as String] as? Int,
          let dictionary = window[kCGWindowBounds as String] as? NSDictionary,
          let bounds = CGRect(dictionaryRepresentation: dictionary) else { continue }
    let on = screens.contains { $0.intersects(bounds) }
    print(id, Int(bounds.minX), Int(bounds.minY), Int(bounds.width), Int(bounds.height), on ? "on" : "off",
          separator: "\t")
}
