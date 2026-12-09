// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: the texture collector's marks (TextureCache::GarbageCollectImages) as pure functions:
// the base from Metal's working set and the charged buffers, an image cap from the Mac's physical
// memory, and the reaction to the system's memory pressure
// (docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md, Part 1).
#pragma once

#include <algorithm>
#include <cstdint>

namespace BbImageBudget {

constexpr std::uint64_t MiB = 1ULL << 20, GiB = 1ULL << 30;
/// Inputs::cap_override for "no cap on any Mac" (BB_IMAGE_BUDGET_MB=0).
constexpr std::uint64_t NoCap = ~0ULL;

/// The image cap on a Mac with `physical` bytes of memory, 0 = none. None until the A/B
/// (plan 2026-12-08-m5-memory-footprint, Task 8) picks one.
constexpr std::uint64_t DefaultCap(std::uint64_t physical) {
    (void)physical;
    return 0;
}

struct Inputs {
    std::uint64_t working_set = 0;  ///< Metal's recommended working set, or BB_GC_BUDGET_MB
    std::uint64_t charged = 0;      ///< resident buffers charged against it
    std::uint64_t physical = 0;     ///< hw.memsize
    std::uint64_t cap_override = 0; ///< BB_IMAGE_BUDGET_MB in bytes, NoCap, or 0 = DefaultCap
    std::uint64_t collect_pct = 70, pressure_pct = 80, critical_pct = 88;
};

struct Marks {
    std::uint64_t base = 0; ///< what the percentages apply to
    std::uint64_t cap = 0;  ///< the image cap in force, 0 = none
    std::uint64_t collect = 0, pressure = 0, critical = 0;
};

/// The working set minus the charged buffers (at least 2 GiB), then at most the image cap.
constexpr Marks Compute(const Inputs& in) {
    Marks m{};
    m.base = in.working_set > in.charged + 2 * GiB ? in.working_set - in.charged : 2 * GiB;
    m.cap = in.cap_override == NoCap ? 0
            : in.cap_override != 0   ? in.cap_override
                                     : DefaultCap(in.physical);
    if (m.cap != 0) {
        m.base = std::min(m.base, m.cap);
    }
    m.collect = m.base / 100 * in.collect_pct;
    m.pressure = m.base / 100 * in.pressure_pct;
    m.critical = m.base / 100 * in.critical_pct;
    return m;
}

/// The marks under the system's memory pressure: level 0 normal, 1 warning, 2 critical. `used`:
/// the collector's usage when the level arrived. The collect mark drops to 75% of it (critical:
/// 50%), never below half the base (the image cap when one applies) and never above the computed
/// mark; pressure and critical keep their distance above it.
constexpr Marks Squeeze(const Marks& m, std::uint64_t used, int level) {
    if (level <= 0) {
        return m;
    }
    const std::uint64_t target = std::max(used / 100 * (level >= 2 ? 50 : 75), m.base / 2);
    if (target >= m.collect) {
        return m;
    }
    Marks s = m;
    s.collect = target;
    s.pressure = target + (m.pressure - m.collect);
    s.critical = target + (m.critical - m.collect);
    return s;
}

} // namespace BbImageBudget
