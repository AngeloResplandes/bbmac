// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// mem_ballast <GB>: a reproducible stand-in for a browser's memory beside the game
// (docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md; tools/m5_pass.sh BALLAST_GB=N).
// Allocates <GB> gigabytes and writes every page (half random bytes, half zeros: the compressor
// gets about 2:1, like a browser's heap), prints "ready <bytes>", then rewrites a rotating 1/64 of
// the pages every second so they stay in use. Exits on SIGTERM or SIGINT, and when its parent
// process exits (checked every second). Built arm64 by build_macos.sh as out/mem_ballast.
// --lock: also mlock the pages (wired: neither compressed nor swapped), a stand-in for memory a
// smaller Mac does not have (tools/m5_pass.sh SMALL_MAC=8).
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

enum { SLICES = 64 };

static volatile sig_atomic_t stop;
static uint64_t rng = 0x9e3779b97f4a7c15ULL;

static void on_signal(int sig) {
    (void)sig;
    stop = 1;
}

/* The first half of the page gets fresh xorshift64 words; the second half stays zero. */
static void fill(unsigned char* page_start, size_t page) {
    uint64_t* words = (uint64_t*)page_start;
    for (size_t i = 0; i < page / 16; i++) {
        rng ^= rng << 13;
        rng ^= rng >> 7;
        rng ^= rng << 17;
        words[i] = rng;
    }
}

int main(int argc, char** argv) {
    int lock = 0;
    if (argc >= 2 && strcmp(argv[1], "--lock") == 0) {
        lock = 1;
        argv++;
        argc--;
    }
    char* end = NULL;
    const double gb = argc == 2 ? strtod(argv[1], &end) : 0;
    if (argc != 2 || end == argv[1] || *end != '\0' || !(gb > 0) || gb > 64) {
        fprintf(stderr, "usage: mem_ballast [--lock] <GB> (0 < GB <= 64)\n");
        return 2;
    }
    const size_t page = (size_t)getpagesize();
    const size_t bytes = ((size_t)(gb * 1073741824.0) + page - 1) / page * page;
    unsigned char* mem = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) {
        perror("mem_ballast: mmap");
        return 1;
    }
    struct sigaction action = {0};
    action.sa_handler = on_signal;
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    const pid_t parent = getppid();
    const size_t pages = bytes / page;
    for (size_t i = 0; i < pages && !stop; i++) fill(mem + i * page, page);
    if (stop) return 0;
    if (lock && mlock(mem, bytes) != 0) {
        perror("mem_ballast: mlock");
        return 1;
    }
    printf("ready %zu%s\n", bytes, lock ? " locked" : "");
    fflush(stdout);
    const size_t per_second = pages / SLICES ? pages / SLICES : 1;
    size_t next = 0;
    while (!stop && getppid() == parent) {
        for (size_t i = 0; i < per_second; i++) {
            fill(mem + next * page, page);
            next = (next + 1) % pages;
        }
        sleep(1); /* a signal ends it early */
    }
    return 0;
}
