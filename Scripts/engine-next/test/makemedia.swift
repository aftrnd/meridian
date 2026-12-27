// The files run-video.sh plays, made here so that every frame and every tone in
// them is known.
//
//   makemedia <folder>
//
//   clip.mp4    two seconds of H.264 with AAC sound, 640 x 360, 30 a second.
//               Frame n is one colour, red 4n, green 255 - 4n, blue 128, with a
//               white square of 64 pixels in its top left corner.
//   clip.wav    the clip's sound: 440 Hz on the left, 880 Hz on the right
//   clip.mp3    four seconds of 440 Hz on the left, 210 Hz on the right
import AVFoundation

let folder = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
let (width, height, frames, rate) = (640, 360, 60, 48_000)
for name in ["clip.mp4", "clip.wav", "clip.mp3"] {
    try? FileManager.default.removeItem(at: folder.appendingPathComponent(name))
}

// MARK: - Sound

let format = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: Double(rate), channels: 2, interleaved: true)!
let sound = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(2 * rate))!
sound.frameLength = sound.frameCapacity
for i in 0..<Int(sound.frameLength) {
    let t = Double(i) / Double(rate)
    sound.int16ChannelData![0][2 * i] = Int16(16_000 * sin(2 * .pi * 440 * t))
    sound.int16ChannelData![0][2 * i + 1] = Int16(16_000 * sin(2 * .pi * 880 * t))
}
try AVAudioFile(forWriting: folder.appendingPathComponent("clip.wav"), settings: format.settings,
                commonFormat: .pcmFormatInt16, interleaved: true).write(from: sound)

// MARK: - The clip

let writer = try AVAssetWriter(outputURL: folder.appendingPathComponent("clip.mp4"), fileType: .mp4)
let picture = AVAssetWriterInput(mediaType: .video, outputSettings: [
    AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: width, AVVideoHeightKey: height,
    AVVideoColorPropertiesKey: [AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
                                AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                                AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2]])
let pixels = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: picture, sourcePixelBufferAttributes: [
    kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
    kCVPixelBufferWidthKey as String: width, kCVPixelBufferHeightKey as String: height])
let track = AVAssetWriterInput(mediaType: .audio, outputSettings: [
    AVFormatIDKey: kAudioFormatMPEG4AAC, AVSampleRateKey: rate, AVNumberOfChannelsKey: 2, AVEncoderBitRateKey: 192_000])
writer.add(picture)
writer.add(track)
guard writer.startWriting() else { fatalError("\(writer.error!)") }
writer.startSession(atSourceTime: .zero)

func append(frame n: Int) {
    var buffer: CVPixelBuffer?
    CVPixelBufferCreate(nil, width, height, kCVPixelFormatType_32BGRA, nil, &buffer)
    CVPixelBufferLockBaseAddress(buffer!, [])
    let base = CVPixelBufferGetBaseAddress(buffer!)!.assumingMemoryBound(to: UInt32.self)
    let colour = UInt32(255) << 24 | UInt32(4 * n) << 16 | UInt32(255 - 4 * n) << 8 | 128
    let row = CVPixelBufferGetBytesPerRow(buffer!) / 4
    for y in 0..<height {
        for x in 0..<width { base[y * row + x] = x < 64 && y < 64 ? 0xFFFF_FFFF : colour }
    }
    CVPixelBufferUnlockBaseAddress(buffer!, [])
    pixels.append(buffer!, withPresentationTime: CMTime(value: CMTimeValue(n), timescale: 30))
}

let description = try CMAudioFormatDescription(audioStreamBasicDescription: format.streamDescription.pointee)
func append(soundAt at: Int, count: Int) {
    var block: CMBlockBuffer?
    CMBlockBufferCreateWithMemoryBlock(allocator: nil, memoryBlock: nil, blockLength: count * 4, blockAllocator: nil,
                                       customBlockSource: nil, offsetToData: 0, dataLength: count * 4, flags: 0,
                                       blockBufferOut: &block)
    CMBlockBufferReplaceDataBytes(with: sound.int16ChannelData![0] + 2 * at, blockBuffer: block!,
                                  offsetIntoDestination: 0, dataLength: count * 4)
    var sample: CMSampleBuffer?
    CMAudioSampleBufferCreateReadyWithPacketDescriptions(
        allocator: nil, dataBuffer: block!, formatDescription: description, sampleCount: count,
        presentationTimeStamp: CMTime(value: CMTimeValue(at), timescale: CMTimeScale(rate)),
        packetDescriptions: nil, sampleBufferOut: &sample)
    track.append(sample!)
}

// The writer takes one kind only as far as the other has come.
var (frame, at, idle) = (0, 0, 0)
while frame < frames || at < Int(sound.frameLength) {
    if frame < frames, picture.isReadyForMoreMediaData {
        append(frame: frame)
        frame += 1
        if frame == frames { picture.markAsFinished() }
        idle = 0
    } else if at < Int(sound.frameLength), track.isReadyForMoreMediaData {
        let count = min(1024, Int(sound.frameLength) - at)
        append(soundAt: at, count: count)
        at += count
        if at == Int(sound.frameLength) { track.markAsFinished() }
        idle = 0
    } else {
        usleep(1000)
        idle += 1
        if idle > 10_000 { fatalError("the writer takes nothing more, at frame \(frame)") }
    }
}
let done = DispatchSemaphore(value: 0)
writer.finishWriting { done.signal() }
done.wait()
guard writer.status == .completed else { fatalError("\(writer.error!)") }

// MARK: - The MP3

// macOS reads MP3 and cannot write it, so its frames are put together here: 128
// kbit/s, 44.1 kHz, stereo, and in each channel one spectral line. Line k stands
// for (k + 1/2) * 44100 / 1152 Hz. From one granule to the next a steady tone's
// phase moves by a quarter turn more than k half turns there, which gives the
// line's signs.
struct Bits {
    var bytes: [UInt8] = []
    var count = 0
    mutating func put(_ value: Int, _ width: Int) {
        for i in (0..<width).reversed() {
            if count % 8 == 0 { bytes.append(0) }
            if value >> i & 1 == 1 { bytes[count / 8] |= 0x80 >> UInt8(count % 8) }
            count += 1
        }
    }
}
let lines = [11, 5]
var mp3 = Data()
for n in 0..<153 {
    var (head, body) = (Bits(), Bits())
    head.put(0xFFFB, 16)            // MPEG-1 Layer III, no checksum
    head.put(0x90, 8)               // 128 kbit/s, 44.1 kHz, no padding
    head.put(0x00, 8)               // two channels, each by itself
    head.put(0, 9 + 3 + 8)          // the data starts here; nothing private; no shared scale factors
    for granule in 0..<2 {
        for line in lines {
            let phase = Double.pi / 4 + Double.pi * (Double(line) + 0.5) * Double(2 * n + granule)
            let start = body.count
            // Fours of values under 2, each a fixed code: 15 less the four as bits, then a sign.
            for _ in 0..<(line / 4) { body.put(15, 4) }
            body.put(15 - (8 >> (line % 4)), 4)
            body.put(cos(phase) > 0 ? 0 : 1, 1)
            head.put(body.count - start, 12)
            head.put(0, 9)          // no pairs of larger values
            head.put(198, 8)        // the gain: 210 is full scale
            head.put(0, 4 + 1)      // no scale factors, a long window
            head.put(0, 3 * 5 + 4 + 3)
            head.put(0b001, 3)      // the fixed codes
        }
    }
    mp3.append(contentsOf: head.bytes)
    mp3.append(contentsOf: body.bytes)
    mp3.append(Data(count: 417 - head.bytes.count - body.bytes.count))
}
try mp3.write(to: folder.appendingPathComponent("clip.mp3"))
