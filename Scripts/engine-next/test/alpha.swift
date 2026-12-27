// How opaque a picture of a window is: alpha <file.png>
// screencapture -o -l <window> keeps the window's own transparency. Prints two
// shares of pixels that are fully opaque, in percent: across the middle half
// of the row 14 points under the top edge (through a title bar), and over the
// whole picture (a window's round corners are never opaque).

import CoreGraphics
import Foundation
import ImageIO

guard CommandLine.arguments.count > 1,
      let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: CommandLine.arguments[1]) as CFURL, nil),
      let image = CGImageSourceCreateImageAtIndex(source, 0, nil) else {
    print("no picture")
    exit(1)
}
let width = image.width, height = image.height
var pixels = [UInt8](repeating: 0, count: width * height * 4)
let context = CGContext(data: &pixels, width: width, height: height, bitsPerComponent: 8, bytesPerRow: width * 4,
                        space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
context.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))

func opaque(rows: Range<Int>, columns: Range<Int>) -> Double {
    var count = 0
    for y in rows { for x in columns where pixels[(y * width + x) * 4 + 3] == 255 { count += 1 } }
    return 100.0 * Double(count) / Double(max(1, rows.count * columns.count))
}
// The picture is in pixels: two to a point on a Retina display.
let scale = max(1, Int((Double(width) / 400.0).rounded()))
let row = min(height - 1, 14 * scale)
print(String(format: "title_bar=%.1f whole=%.1f size=%dx%d", opaque(rows: row..<(row + 1), columns: (width / 4)..<(width * 3 / 4)),
             opaque(rows: 0..<height, columns: 0..<width), width, height))
