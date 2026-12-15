// SPDX-License-Identifier: GPL-2.0-only
import AVFoundation
import Foundation

let arguments = CommandLine.arguments.dropFirst()
guard arguments.count == 2 || (arguments.count == 3 && arguments.last == "--after-interruption") else {
    print("Usage: swift check_ios_rotation.swift GAME_LOG RECORDING [--after-interruption]")
    exit(2)
}

let paths = Array(arguments)
let log = try String(contentsOfFile: paths[0], encoding: .utf8)
let afterInterruption = paths.count == 3
let request = #/mobile_geometry: request version=(\d+).*drawable=(\d+)x(\d+)/#
let guest = #/mobile_geometry: guest version=(\d+).*target=(\d+)x(\d+) drawable=(\d+)x(\d+)/#
let present = #/mobile_geometry: presented version=(\d+)/#
var issues: [String] = []
var eligible = !afterInterruption
var sawInactivity = false
var pending: (version: Substring, width: Int, height: Int, guestMatches: Bool)?
var lastOrientation: Bool?
var rotations = 0

for line in log.split(separator: "\n") {
    if line.contains("ios_lifecycle: active=false") {
        sawInactivity = true
        eligible = false
        pending = nil
        lastOrientation = nil
    } else if line.contains("ios_lifecycle: active=true") {
        eligible = !afterInterruption || sawInactivity
    }
    guard eligible else { continue }

    if let match = line.firstMatch(of: request), let width = Int(match.2), let height = Int(match.3) {
        if let frame = pending, (frame.width < frame.height) != (width < height) {
            issues.append("Geometry \(frame.version) was superseded by a rotation before presentation.")
        }
        pending = (match.1, width, height, false)
    } else if let match = line.firstMatch(of: guest), let frame = pending, frame.version == match.1,
              let width = Int(match.2), let height = Int(match.3) {
        pending?.guestMatches = width > 0 && height > 0 &&
            abs(Double(width) / Double(height) - Double(frame.width) / Double(frame.height)) <= 0.01 &&
            Int(match.4) == frame.width && Int(match.5) == frame.height
    } else if let match = line.firstMatch(of: present), let frame = pending, frame.version == match.1 {
        if frame.guestMatches {
            let portrait = frame.width < frame.height
            if let previous = lastOrientation, previous != portrait { rotations += 1 }
            lastOrientation = portrait
        } else {
            issues.append("Geometry \(frame.version) was presented without matching guest and drawable ratios.")
        }
        pending = nil
    }
}
if afterInterruption && !sawInactivity { issues.append("The log contains no iOS interruption.") }
if rotations < 2 { issues.append("Expected at least two completed orientation changes. Found \(rotations).") }
if let pending { issues.append("Geometry \(pending.version) never reached the display.") }

func hasMagentaBand(_ buffer: CVPixelBuffer) -> Bool {
    CVPixelBufferLockBaseAddress(buffer, .readOnly)
    defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
    guard let pixels = CVPixelBufferGetBaseAddress(buffer)?.assumingMemoryBound(to: UInt8.self) else {
        return false
    }
    let grid = 32
    let width = CVPixelBufferGetWidth(buffer)
    let height = CVPixelBufferGetHeight(buffer)
    let stride = CVPixelBufferGetBytesPerRow(buffer)
    var columns = Array(repeating: 0, count: grid)
    var rows = columns
    for row in 0..<grid {
        let y = (2 * row + 1) * height / (2 * grid)
        for column in 0..<grid {
            let x = (2 * column + 1) * width / (2 * grid)
            let offset = y * stride + 4 * x
            if pixels[offset] >= 225 && pixels[offset + 1] <= 40 && pixels[offset + 2] >= 225 {
                columns[column] += 1
                rows[row] += 1
            }
        }
    }
    return [rows, columns].contains { counts in
        var contiguous = 0
        for count in counts {
            contiguous = count >= 27 ? contiguous + 1 : 0
            if contiguous >= 4 { return true }
        }
        return false
    }
}

let video = AVURLAsset(url: URL(fileURLWithPath: paths[1]))
guard let track = try await video.loadTracks(withMediaType: .video).first else {
    print("No video track found in the rotation recording.")
    exit(2)
}
let reader = try AVAssetReader(asset: video)
let output = AVAssetReaderTrackOutput(track: track, outputSettings: [
    kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA
])
output.alwaysCopiesSampleData = false
reader.add(output)
guard reader.startReading() else {
    print(reader.error?.localizedDescription ?? "Could not read the rotation recording.")
    exit(2)
}
var frames = 0
var magentaFrames = 0
while let sample = output.copyNextSampleBuffer() {
    guard let pixels = CMSampleBufferGetImageBuffer(sample) else { continue }
    frames += 1
    if hasMagentaBand(pixels) {
        magentaFrames += 1
        if magentaFrames == 1 { print("First magenta band at \(sample.presentationTimeStamp.seconds)s.") }
    }
}
if reader.status != .completed || frames == 0 {
    print(reader.error?.localizedDescription ?? "No decoded frames in the rotation recording.")
    exit(2)
}
if magentaFrames > 0 { issues.append("Found a magenta band in \(magentaFrames) of \(frames) frames.") }
for issue in issues { print(issue) }
print("\(rotations) completed orientation changes, \(frames) video frames checked.")
exit(issues.isEmpty ? 0 : 1)
