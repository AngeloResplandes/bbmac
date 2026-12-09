// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// gpu/shim/bbport_image_budget.h (build_macos.sh --test).
#include <cstdio>

#include "bbport_image_budget.h"
#include "bbport_memory_pressure.h"

using namespace BbImageBudget;

static int failures = 0;
#define CHECK(c)                                                                   \
    do {                                                                           \
        if (!(c)) {                                                                \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                            \
        }                                                                          \
    } while (0)

// The 16 GB M5's log (FINDINGS 2026-12-08): working set 12,124 MiB, marks 3822 / 4368 / 4805 MiB.
static Inputs Mac16(std::uint64_t cap_override = 0) {
    Inputs in;
    in.working_set = 12124 * MiB;
    in.charged = 6664 * MiB;
    in.physical = 16 * GiB;
    in.cap_override = cap_override;
    return in;
}

int main() {
    // As before this change: no cap, base = working set - charged.
    Marks m = Compute(Mac16());
    CHECK(m.base == 5460 * MiB && m.cap == 0);
    CHECK(m.collect == 5460 * MiB / 100 * 70);
    CHECK(m.pressure == 5460 * MiB / 100 * 80);
    CHECK(m.critical == 5460 * MiB / 100 * 88);
    // Rounded as the "Texture budget" line prints them.
    CHECK((m.collect + MiB / 2) / MiB == 3822 && (m.pressure + MiB / 2) / MiB == 4368 &&
          (m.critical + MiB / 2) / MiB == 4805);

    // The 2 GiB floor when the charged buffers take almost everything.
    Inputs heavy = Mac16();
    heavy.charged = 11 * GiB;
    CHECK(Compute(heavy).base == 2 * GiB);

    // BB_IMAGE_BUDGET_MB on any Mac, below the floor too; a cap above the base does not raise it.
    m = Compute(Mac16(2048 * MiB));
    CHECK(m.base == 2048 * MiB && m.cap == 2048 * MiB && m.collect == 2048 * MiB / 100 * 70);
    Inputs big = Mac16(2048 * MiB);
    big.physical = 32 * GiB;
    CHECK(Compute(big).base == 2048 * MiB);
    CHECK(Compute(Mac16(1536 * MiB)).base == 1536 * MiB);
    m = Compute(Mac16(8192 * MiB));
    CHECK(m.base == 5460 * MiB && m.cap == 8192 * MiB);
    m = Compute(Mac16(NoCap));
    CHECK(m.base == 5460 * MiB && m.cap == 0);

    // The percentages come from the inputs (BB_GC_TRIGGER/PRESSURE/CRITICAL, low-VRAM defaults).
    Inputs pct = Mac16();
    pct.pressure_pct = 90;
    pct.critical_pct = 95;
    m = Compute(pct);
    CHECK(m.pressure == 5460 * MiB / 100 * 90 && m.critical == 5460 * MiB / 100 * 95);

    // No default cap yet, on any Mac.
    for (std::uint64_t gb : {8, 16, 24, 32, 48}) {
        CHECK(DefaultCap(gb * GiB) == 0);
    }

    // Memory pressure: normal keeps the marks; a usage below the target changes nothing.
    const Marks base = Compute(Mac16());
    Marks s = Squeeze(base, 2400 * MiB, 0);
    CHECK(s.collect == base.collect && s.pressure == base.pressure && s.critical == base.critical);
    s = Squeeze(base, 6000 * MiB, 1); // 75% of 6000 = 4500 > 3822: unchanged
    CHECK(s.collect == base.collect);
    // Warning: 75% of 4800 = 3600 MiB; the other marks keep their distance.
    s = Squeeze(base, 4800 * MiB, 1);
    CHECK(s.collect == 4800 * MiB / 100 * 75);
    CHECK(s.pressure - s.collect == base.pressure - base.collect);
    CHECK(s.critical - s.collect == base.critical - base.collect);
    // Never below half the base: 75% of 2400 = 1800 < 2730.
    s = Squeeze(base, 2400 * MiB, 1);
    CHECK(s.collect == base.base / 2);
    // With a 3072 MiB cap (collect 2150): warning 75% of 2600 = 1950; critical 50% = 1300 is
    // below half the cap, 1536.
    const Marks capped = Compute(Mac16(3072 * MiB));
    CHECK(Squeeze(capped, 2600 * MiB, 1).collect == 2600 * MiB / 100 * 75);
    CHECK(Squeeze(capped, 2600 * MiB, 2).collect == 1536 * MiB);
    CHECK(Squeeze(capped, 2600 * MiB, 2).critical == 1536 * MiB + (capped.critical - capped.collect));

    // The pressure source's flags and BB_MEMORY_PRESSURE (bbport_memory_pressure.h).
    CHECK(BbMemoryPressure::LevelFromFlags(DISPATCH_MEMORYPRESSURE_NORMAL) == 0);
    CHECK(BbMemoryPressure::LevelFromFlags(DISPATCH_MEMORYPRESSURE_WARN) == 1);
    CHECK(BbMemoryPressure::LevelFromFlags(DISPATCH_MEMORYPRESSURE_CRITICAL) == 2);
    CHECK(BbMemoryPressure::StartLevel(nullptr, false) == -1);
    CHECK(BbMemoryPressure::StartLevel(nullptr, true) == 0);
    CHECK(BbMemoryPressure::StartLevel("", true) == 0);
    CHECK(BbMemoryPressure::StartLevel("0", true) == -1);
    CHECK(BbMemoryPressure::StartLevel("1", false) == 0);
    CHECK(BbMemoryPressure::StartLevel("warn", false) == 1);
    CHECK(BbMemoryPressure::StartLevel("critical", false) == 2);
    if (failures) {
        std::fprintf(stderr, "%d image budget checks failed\n", failures);
        return 1;
    }
    std::printf("image budget tests passed\n");
    return 0;
}
