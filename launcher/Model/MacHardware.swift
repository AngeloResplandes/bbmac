// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
import IOKit

/// The Mac's chip, GPU and memory (sysctl, IOKit): for the recommended settings
/// (Recommendation.swift) and the benchmark report's header.
struct MacHardware: Equatable {
    enum Variant: String { case base, pro, max, ultra }

    /// machdep.cpu.brand_string: "Apple M4 Max".
    var chip: String
    /// AGXAccelerator's gpu-core-count; nil when IOKit doesn't say.
    var gpuCores: Int?
    /// hw.memsize in GiB (what Apple sells as "16 GB").
    var memoryGB: Int
    var performanceCores = 0
    var efficiencyCores = 0

    /// The n of "M<n>": "Apple M4 Max" -> 4; nil for a chip name without one.
    var generation: Int? {
        for word in chip.split(separator: " ") where word.hasPrefix("M") {
            if let n = Int(word.dropFirst()) { return n }
        }
        return nil
    }

    var variant: Variant {
        let words = chip.lowercased().split(separator: " ").map(String.init)
        for v in [Variant.ultra, .max, .pro] where words.contains(v.rawValue) { return v }
        return .base
    }

    /// Stored in launch.conf (BB_HARDWARE): a different one means the settings were made on another Mac.
    var signature: String { "\(chip)|\(gpuCores ?? 0)|\(memoryGB)" }

    /// "Apple M5, 8-core GPU, 16 GB".
    var description: String {
        [chip, gpuCores.map { "\($0)-core GPU" }, "\(memoryGB) GB"].compactMap { $0 }.joined(separator: ", ")
    }

    static func current() -> MacHardware {
        MacHardware(chip: sysctlString("machdep.cpu.brand_string"), gpuCores: agxGPUCores(),
                    memoryGB: sysctlInt("hw.memsize") >> 30,
                    performanceCores: sysctlInt("hw.perflevel0.physicalcpu"),
                    efficiencyCores: sysctlInt("hw.perflevel1.physicalcpu"))
    }

    static func sysctlString(_ name: String) -> String {
        var size = 0
        guard sysctlbyname(name, nil, &size, nil, 0) == 0, size > 0 else { return "unknown" }
        var bytes = [CChar](repeating: 0, count: size)
        guard sysctlbyname(name, &bytes, &size, nil, 0) == 0 else { return "unknown" }
        return String(cString: bytes)
    }

    static func sysctlInt(_ name: String) -> Int {
        var value: Int64 = 0
        var size = MemoryLayout<Int64>.size
        guard sysctlbyname(name, &value, &size, nil, 0) == 0 else { return 0 }
        // 4-byte values fill the low half.
        return size == 4 ? Int(Int32(truncatingIfNeeded: value)) : Int(value)
    }

    /// AGXAccelerator's gpu-core-count (Apple GPUs; best effort).
    static func agxGPUCores() -> Int? {
        var iterator: io_iterator_t = 0
        guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("AGXAccelerator"), &iterator) == KERN_SUCCESS else {
            return nil
        }
        defer { IOObjectRelease(iterator) }
        var service = IOIteratorNext(iterator)
        while service != 0 {
            defer { IOObjectRelease(service); service = IOIteratorNext(iterator) }
            if let value = IORegistryEntryCreateCFProperty(service, "gpu-core-count" as CFString, kCFAllocatorDefault, 0)?
                .takeRetainedValue() as? Int {
                return value
            }
        }
        return nil
    }
}
