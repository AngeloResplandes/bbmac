// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
/* The loader's bounds rules for boot.bin segments (probe.c), in a header so
 * tests/test_loader_bounds.c checks the same code. */
#pragma once
#include <stdint.h>

/* One boot.bin segment: image offset, p_memsz and ELF p_flags (1 = X, 2 = W, 4 = R). */
typedef struct { uint64_t address, size, flags; } Segment;

/* [address, address + bytes) lies inside one segment's [address, address + size). */
static inline int mapped(const Segment *segments, uint64_t count, uint64_t address, uint64_t bytes) {
    for (uint64_t i = 0; i < count; ++i)
        if (address >= segments[i].address && bytes <= segments[i].size &&
            address - segments[i].address <= segments[i].size - bytes) return 1;
    return 0;
}

/* Patches may also write past an executable segment's end up to its 4 KiB page boundary: those
 * bytes are mapped with the segment on every host (and PS4) and unused by the game, so they hold
 * patch code that does not fit in place (scripts/cave.py: the 1.09 code segment ends at
 * 0x50d96dc, its caves fill [0x50d9700, 0x50da000)). On macOS the image is allocated page-rounded
 * and protect() maps round_page(size) with the segment's flags, so the tail is RX like the code;
 * the next segment starts on a page boundary (probe.c checks), so it never overlaps the tail.
 * Non-executable segments get no tail: data past p_memsz is not a patch target.
 * Ported from Supermedo/bloodborne_pc c065c80. */
static inline int patchable(const Segment *segments, uint64_t count, uint64_t address, uint64_t bytes) {
    if (mapped(segments, count, address, bytes)) return 1;
    for (uint64_t i = 0; i < count; ++i) {
        const uint64_t end = segments[i].address + segments[i].size, tail = (end + 4095) & ~(uint64_t)4095;
        if ((segments[i].flags & 1) && address >= end && bytes <= tail - end && address - end <= tail - end - bytes)
            return 1;
    }
    return 0;
}
