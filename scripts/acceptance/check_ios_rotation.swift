// SPDX-License-Identifier: GPL-2.0-only
import AVFoundation
import Foundation

let paths = Array(CommandLine.arguments.dropFirst())
let options = paths.dropFirst(2)
guard paths.count >= 2, Set(options).count == options.count,
      options.allSatisfy({ ["--after-interruption", "--preserve-scale", "--portrait-startup"].contains($0) }),
      !options.contains("--portrait-startup") || options.count == 1 else {
    print("Usage: swift check_ios_rotation.swift GAME_LOG RECORDING [--after-interruption] [--preserve-scale]")
    print("   or: swift check_ios_rotation.swift GAME_LOG RECORDING --portrait-startup")
    exit(2)
}

let log = try String(contentsOfFile: paths[0], encoding: .utf8)
let afterInterruption = options.contains("--after-interruption")
let preserveScale = options.contains("--preserve-scale")
let portraitStartup = options.contains("--portrait-startup")
let request = #/mobile_geometry: request version=(\d+).*drawable=(\d+)x(\d+)/#
let guest = #/mobile_geometry: guest version=(\d+).*target=(\d+)x(\d+) drawable=(\d+)x(\d+)/#
let density = #/mobile_geometry: iOS density version=(\d+) render=(\d+)x(\d+) previous_render=(\d+)x(\d+) previous_drawable=(\d+)x(\d+) multiplier=(\d+) mode=(\w+)/#
let present = #/mobile_geometry: presented version=(\d+)/#
let startup = #/mobile_geometry: iOS startup version=(\d+) basis=\d+x(\d+) tier=(\d+)p multiplier=(\d+) mode=(quality|performance)\b/#

func checkPortraitStartup() -> String? {
    guard let first = log.firstMatch(of: present)?.1,
          let plan = log.matches(of: startup).first(where: { $0.1 == first }),
          let frame = log.matches(of: guest).first(where: { $0.1 == first }),
          let basisHeight = Double(plan.2), let tier = Double(plan.3), let multiplier = Double(plan.4),
          let width = Double(frame.2), let height = Double(frame.3),
          let drawableWidth = Double(frame.4), let drawableHeight = Double(frame.5),
          basisHeight > 0, multiplier > 0, width > 0, height > 0,
          drawableWidth > 0, drawableWidth < drawableHeight else {
        return "The first presentation lacks adaptive portrait startup geometry."
    }
    let ratio = min(1, tier / basisHeight)
    let renderWidth = width * multiplier
    let renderHeight = height * multiplier
    let tolerance = multiplier + 1  // Guest and device pixel rounding.
    guard abs(renderWidth - drawableWidth * ratio) <= tolerance,
          abs(renderHeight - drawableHeight * ratio) <= tolerance else {
        return "First portrait target \(Int(renderWidth))x\(Int(renderHeight)) did not preserve the startup render scale."
    }
    return nil
}

var issues: [String] = []
var eligible = !afterInterruption
var sawInactivity = false
var pending: (version: Substring, width: Int, height: Int, guestMatches: Bool, scaleMatches: Bool)?
var lastOrientation: Bool?
var rotations = 0

for line in log.split(separator: "\n") where !portraitStartup {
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
        pending = (match.1, width, height, false, false)
    } else if preserveScale, let match = line.firstMatch(of: density), let frame = pending,
              frame.version == match.1, let width = Double(match.2), let height = Double(match.3),
              let oldWidth = Double(match.4), let oldHeight = Double(match.5),
              let oldDrawableWidth = Double(match.6), let oldDrawableHeight = Double(match.7),
              let multiplier = Double(match.8), oldWidth > 0, oldHeight > 0,
              oldDrawableWidth > 0, oldDrawableHeight > 0,
              (oldDrawableWidth < oldDrawableHeight) != (frame.width < frame.height),
              match.9 == "quality" || match.9 == "performance" {
        let horizontalRatio = Double(frame.width) / oldDrawableHeight
        let verticalRatio = Double(frame.height) / oldDrawableWidth
        // The target uses integer guest pixels before applying the GPU multiplier.
        pending?.scaleMatches = abs(width - oldHeight * horizontalRatio) <= multiplier * (1 + horizontalRatio) &&
            abs(height - oldWidth * verticalRatio) <= multiplier * (1 + verticalRatio)
    } else if let match = line.firstMatch(of: guest), let frame = pending, frame.version == match.1,
              let width = Int(match.2), let height = Int(match.3) {
        pending?.guestMatches = width > 0 && height > 0 &&
            abs(Double(width) / Double(height) - Double(frame.width) / Double(frame.height)) <= 0.01 &&
            Int(match.4) == frame.width && Int(match.5) == frame.height
    } else if let match = line.firstMatch(of: present), let frame = pending, frame.version == match.1 {
        if frame.guestMatches {
            let portrait = frame.width < frame.height
            if let previous = lastOrientation, previous != portrait {
                rotations += 1
                if preserveScale && !frame.scaleMatches {
                    issues.append("Geometry \(frame.version) reached the display without preserving the adaptive render scale.")
                }
            }
            lastOrientation = portrait
        } else {
            issues.append("Geometry \(frame.version) was presented without matching guest and drawable ratios.")
        }
        pending = nil
    }
}
if portraitStartup {
    if let issue = checkPortraitStartup() { issues.append(issue) }
} else {
    if afterInterruption && !sawInactivity { issues.append("The log contains no iOS interruption.") }
    if rotations < 2 { issues.append("Expected at least two completed orientation changes. Found \(rotations).") }
    if let pending { issues.append("Geometry \(pending.version) never reached the display.") }
}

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
print(portraitStartup ? "Portrait startup, \(frames) video frames checked."
                      : "\(rotations) completed orientation changes, \(frames) video frames checked.")
exit(issues.isEmpty ? 0 : 1)
