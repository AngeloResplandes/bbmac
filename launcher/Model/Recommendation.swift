// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

/// The display settings the launcher recommends for a Mac (docs/DESIGN_RECOMMENDED_SETTINGS.md).
/// Only these fields change: effects, controls, full screen and the rest stay the player's.
struct RecommendedProfile: Equatable {
    enum Basis: Equatable {
        /// From the chip's GPU cores and generation.
        case estimated
        /// From this Mac's benchmark (its summary.json date).
        case measured(date: String)
    }

    var output: PixelSize
    var upscaler: Upscaler
    var preset: Int
    var frameCap: FrameCap
    /// Nothing reaches 30 FPS by the estimate: the lightest profile, with a warning.
    var belowMinimum = false
    var basis: Basis

    /// "1280 × 720, MetalFX Quality, 60 FPS cap".
    var summary: String {
        let scaling = upscaler.usesPreset ? "\(upscaler.label) \(Resolution.presetNames[preset])" : "native"
        return "\(output), \(scaling), \(frameCap.rawValue) FPS cap"
    }

    func apply(to settings: inout GameSettings) {
        settings.ultrawide = false
        settings.output = output
        settings.upscaler = upscaler
        settings.preset = preset
        settings.frameCap = frameCap
        settings.gameTiming = .fixed
        settings.textureCompression = true
    }

    /// What Apply changes, one line per setting, in the launcher's words.
    func changes(from settings: GameSettings) -> [String] {
        var lines: [String] = []
        if settings.ultrawide { lines.append("Ultrawide or 16:10: on → off") }
        if settings.output != output { lines.append("Output resolution: \(settings.output) → \(output)") }
        if settings.upscaler != upscaler { lines.append("Upscaler: \(settings.upscaler.label) → \(upscaler.label)") }
        if upscaler.usesPreset && settings.preset != preset {
            lines.append("Quality: \(Resolution.presetNames[settings.preset]) → \(Resolution.presetNames[preset])")
        }
        if settings.frameCap != frameCap { lines.append("Frame rate cap: \(settings.frameCap.label) → \(frameCap.label)") }
        if settings.gameTiming != .fixed { lines.append("Game timing: \(settings.gameTiming.label) → \(GameTiming.fixed.label)") }
        if !settings.textureCompression { lines.append("Texture compression: off → on") }
        return lines
    }
}

enum Recommendation {
    /// GPU speed per core relative to the M1 (docs/DESIGN_RECOMMENDED_SETTINGS.md). M5 is measured
    /// against the M4 Max's per-pixel cost (docs/FINDINGS.md, 2026-12-07); M1-M4 are estimates.
    static let generationFactors: [Int: Double] = [1: 1.0, 2: 1.15, 3: 1.35, 4: 1.5, 5: 1.36]
    /// When IOKit gives no core count: the smallest common configuration of each variant.
    static let defaultGPUCores: [MacHardware.Variant: Int] = [.base: 8, .pro: 14, .max: 30, .ultra: 60]
    /// GPU time a frame that does not depend on resolution: M5 5.1 ms (1080p vs 720p native),
    /// M4 Max 4.5 ms (1080p vs 1440p native).
    static let fixedFrameMs = 5.0
    /// GPU time per rendered megapixel on one M1-equivalent core: the M4 Max's 0.8 ms/MP
    /// (1080p vs 1440p native) × 40 cores × 1.5.
    static let megapixelMsPerCore = 48.0
    /// MetalFX's cost per output megapixel, in rendered megapixels (M5 at 1080p: 10.9 ms with
    /// MetalFX Quality against 9.2 ms for a native 1280 × 720 frame).
    static let metalFXOutputWeight = 0.19
    /// The heaviest 5-second windows of 10 minutes' play against the stand the constants come from
    /// (M5, MetalFX Quality: 17.35 ms against 10.9 ms).
    static let playFactor = 1.59
    /// The share of the frame those windows may fill: single frames run heavier than a window.
    static let safety = 0.90
    /// Below this many lines the upscaled image is too soft to recommend.
    static let minimumRenderHeight = 480
    /// The benchmark renders 1920 × 1080 native.
    static let benchmarkMegapixels = 1920.0 * 1080 / 1_000_000

    /// GPU speed in M1-equivalent cores.
    static func estimatedSpeed(_ mac: MacHardware) -> Double {
        let cores = mac.gpuCores ?? defaultGPUCores[mac.variant] ?? 8
        let newest = generationFactors.keys.max() ?? 1
        let factor = mac.generation.map { generationFactors[min($0, newest)] ?? 1.0 } ?? 1.0
        return Double(cores) * factor
    }

    /// From the benchmark's throughput pass (1920 × 1080 native, uncapped): its frame time less the
    /// fixed part is the per-pixel part. A game-CPU-limited or heavier scene reads slower (safe side).
    static func measuredSpeed(throughputFPS: Double) -> Double {
        let pixelMs = max(1000 / throughputFPS - fixedFrameMs, 0.5)
        return megapixelMsPerCore * benchmarkMegapixels / pixelMs
    }

    /// Estimated GPU time a frame, standing where the constants were measured.
    static func frameMs(speed: Double, output: PixelSize, preset: Int) -> Double {
        let render = Resolution.renderSize(output: output, preset: preset)
        var megapixels = Double(render.width * render.height) / 1_000_000
        if preset > 0 { megapixels += metalFXOutputWeight * Double(output.width * output.height) / 1_000_000 }
        return fixedFrameMs + megapixelMsPerCore / max(speed, 0.01) * megapixels
    }

    /// docs/FINDINGS.md "16 GB Macs": above 1080p the game's graphics outgrow 24 GB or less.
    static func maxOutput(memoryGB: Int) -> PixelSize {
        if memoryGB <= 8 { return PixelSize(1280, 720) }
        if memoryGB <= 24 { return PixelSize(1920, 1080) }
        return PixelSize(3840, 2160)
    }

    static func memoryNote(memoryGB: Int) -> String? {
        if memoryGB <= 8 {
            return "Macs with 8 GB of memory are untested: the game may not start or may run out of memory."
        }
        if memoryGB <= 24 {
            return "Output stays at 1080p or lower: above it the game's graphics can outgrow the memory of Macs with 24 GB or less."
        }
        return nil
    }

    /// The largest output, then the largest render, whose heaviest play fits 60 FPS, else 30
    /// (docs/DESIGN_RECOMMENDED_SETTINGS.md).
    static func profile(speed: Double, memoryGB: Int, display: PixelSize?, basis: RecommendedProfile.Basis) -> RecommendedProfile {
        let limit = maxOutput(memoryGB: memoryGB)
        let outputs = Resolution.outputs.filter { o in
            o.width <= limit.width && o.height <= limit.height
                && (display.map { o.width <= $0.width && o.height <= $0.height } ?? true)
        }
        for cap in [FrameCap.fps60, .fps30] {
            let budget = 1000 / Double(cap.rawValue) * safety
            var best: (output: Int, render: Int, size: PixelSize, preset: Int)?
            for output in outputs {
                for preset in 0...3 {
                    let render = Resolution.renderSize(output: output, preset: preset)
                    guard render.height >= minimumRenderHeight,
                          frameMs(speed: speed, output: output, preset: preset) * playFactor <= budget else { continue }
                    let key = (output.width * output.height, render.width * render.height)
                    if best.map({ key > ($0.output, $0.render) }) ?? true { best = (key.0, key.1, output, preset) }
                }
            }
            if let best {
                return RecommendedProfile(output: best.size, upscaler: best.preset == 0 ? .off : .metalfx,
                                          preset: best.preset, frameCap: cap, basis: basis)
            }
        }
        return RecommendedProfile(output: PixelSize(1280, 720), upscaler: .metalfx, preset: 1, frameCap: .fps30,
                                  belowMinimum: true, basis: basis)
    }

    /// This Mac's profile: measured when `benchmark` (a run on this Mac) has a throughput result.
    static func profile(for mac: MacHardware, display: PixelSize?, benchmark: BenchmarkSummary? = nil) -> RecommendedProfile {
        if let benchmark, let fps = benchmark.throughputFPS {
            return profile(speed: measuredSpeed(throughputFPS: fps), memoryGB: mac.memoryGB, display: display,
                           basis: .measured(date: benchmark.date))
        }
        return profile(speed: estimatedSpeed(mac), memoryGB: mac.memoryGB, display: display, basis: .estimated)
    }
}

extension BenchmarkSummary {
    /// The throughput pass's average FPS (1920 × 1080 native, uncapped), when it finished.
    var throughputFPS: Double? { passes.first { $0.pass == .throughput && $0.ok }?.frames?.averageFPS }
}

extension BenchmarkSummary {
    /// Run on the same chip, GPU core count and memory.
    func ran(on mac: MacHardware) -> Bool {
        system.chip == mac.chip && system.gpuCores == mac.gpuCores && system.memoryGB == mac.memoryGB
    }
}

extension Recommendation {
    /// The newest run in `folder` (~/Library/Logs/Bloodborne/Benchmarks: one folder per run, named by
    /// date) made on this Mac, with a finished throughput pass and no extra BB_ variables (A/B runs).
    static func latestBenchmark(in folder: URL, for mac: MacHardware) -> BenchmarkSummary? {
        let runs = ((try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []).sorted(by: >)
        for run in runs {
            let url = folder.appendingPathComponent(run).appendingPathComponent("summary.json")
            guard let data = try? Data(contentsOf: url),
                  let summary = try? JSONDecoder().decode(BenchmarkSummary.self, from: data),
                  summary.ran(on: mac), summary.extra == nil, summary.throughputFPS != nil else { continue }
            return summary
        }
        return nil
    }
}

/// What the launcher does with the recommended settings when it reads the settings.
enum RecommendationPrompt: Equatable {
    /// No bbport.ini: the first start; apply without asking.
    case applyNow
    /// Settings from before this feature: remember this Mac, don't ask.
    case recordOnly
    /// The settings were made on another Mac: offer the recommendation.
    case askNewMac
    case none

    static func decide(settingsExist: Bool, saved: String?, current: String) -> RecommendationPrompt {
        guard settingsExist else { return .applyNow }
        guard let saved else { return .recordOnly }
        return saved == current ? .none : .askNewMac
    }
}
