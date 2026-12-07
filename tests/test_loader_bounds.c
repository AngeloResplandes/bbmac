// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
/* The loader's patch bounds (src/loader_bounds.h) on the 1.09 eboot's segment layout.
 *
 *   loader-bounds-test                      unit checks
 *   loader-bounds-test patches.bin          also: every write in a BBPATCH2 file passes the
 *                                           loader's rule (tests/test_code_patches.py runs this
 *                                           on the patch builder's default output)
 *   loader-bounds-test --memsz patches.bin  the same with the old rule (segment p_memsz only),
 *                                           to show it rejects the code caves */
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "loader_bounds.h"

/* boot.bin of the 1.09 eboot (scripts/prepare.py writes p_memsz): code RX, data RW. */
static const Segment layout[] = {{0x0, 0x50d96dc, 5}, {0x50dc000, 0x5f70f4, 6}};
static const uint64_t nlayout = sizeof(layout) / sizeof(*layout);

static uint64_t read64(FILE *f, int *ok) {
    unsigned char b[8];
    if (fread(b, 1, 8, f) != 8) { *ok = 0; return 0; }
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = v << 8 | b[i];
    return v;
}

/* Returns the number of writes the rule rejects, or -1 for a malformed file. */
static int check_file(const char *path, int memsz_only) {
    FILE *f = fopen(path, "rb");
    char magic[8];
    int ok = 1, rejected = 0;
    if (!f || fread(magic, 1, 8, f) != 8 || memcmp(magic, "BBPATCH2", 8)) { if (f) fclose(f); return -1; }
    read64(f, &ok);
    uint64_t count = read64(f, &ok);
    for (uint64_t i = 0; ok && i < count; ++i) {
        uint64_t offset = read64(f, &ok), length = read64(f, &ok);
        if (!ok || fseek(f, (long)length, SEEK_CUR)) { ok = 0; break; }
        int accepted = memsz_only ? mapped(layout, nlayout, offset, length) : patchable(layout, nlayout, offset, length);
        if (!accepted) {
            printf("rejected: write at %#" PRIx64 " (%" PRIu64 " bytes)\n", offset, length);
            ++rejected;
        }
    }
    if (ok && fgetc(f) != EOF) ok = 0;
    fclose(f);
    if (!ok) return -1;
    printf("%s: %" PRIu64 " writes, %d rejected by the %s rule\n", path, count, rejected,
           memsz_only ? "p_memsz" : "loader's");
    return rejected;
}

int main(int argc, char **argv) {
    /* The cave writes the review found rejected by the p_memsz rule (cloth_time, cloth,
     * foliage_time, air_drag, effect_time, crash_guards): all inside [0x50d9700, 0x50da000). */
    static const uint64_t caves[][2] = {{0x50d9830, 100}, {0x50d9a70, 144}, {0x50d9d00, 589}, {0x50d9fe4, 28},
                                        {0x50d9f50, 148}, {0x50d9c60, 160}, {0x50d9894, 44}, {0x50d98c0, 25}};
    for (size_t i = 0; i < sizeof(caves) / sizeof(*caves); ++i) {
        assert(!mapped(layout, nlayout, caves[i][0], caves[i][1]));
        assert(patchable(layout, nlayout, caves[i][0], caves[i][1]));
        assert(patchable(layout, nlayout, caves[i][0], 1)); /* a rebased pointer into the cave */
    }
    /* Inside a segment: as before. */
    assert(patchable(layout, nlayout, 0x0, 0x50d96dc));
    assert(patchable(layout, nlayout, 0x50dc000, 0x5f70f4));
    /* The whole code tail, and nothing past its page. */
    assert(patchable(layout, nlayout, 0x50d96dc, 0x50da000 - 0x50d96dc));
    assert(patchable(layout, nlayout, 0x50d9fff, 1));
    assert(!patchable(layout, nlayout, 0x50d9fff, 2));
    assert(!patchable(layout, nlayout, 0x50da000, 1));
    assert(!patchable(layout, nlayout, 0x50db000, 1));
    /* A write may not straddle the segment's end (as on the PC). */
    assert(!patchable(layout, nlayout, 0x50d96d0, 0x20));
    /* No tail for the non-executable data segment (ends at 0x56d30f4). */
    assert(!patchable(layout, nlayout, 0x56d30f4, 1));
    assert(!patchable(layout, nlayout, 0x56d3f80, 16));
    /* Overflowing lengths are refused. */
    assert(!patchable(layout, nlayout, 0x50d9700, UINT64_MAX));
    assert(!patchable(layout, nlayout, UINT64_MAX, 1));
    /* A code segment that ends on a page boundary has no tail. */
    static const Segment aligned[] = {{0x0, 0x2000, 5}};
    assert(!patchable(aligned, 1, 0x2000, 1));
    int memsz_only = argc > 1 && !strcmp(argv[1], "--memsz");
    for (int i = 1 + memsz_only; i < argc; ++i) {
        int rejected = check_file(argv[i], memsz_only);
        if (rejected < 0) { fprintf(stderr, "%s: malformed patch file\n", argv[i]); return 2; }
        if (rejected) return 1;
    }
    puts("loader bounds: OK");
    return 0;
}
