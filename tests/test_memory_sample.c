// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// host/bbgpu_memory.h on both architectures (build_macos.sh --test).
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "host/bbgpu_memory.h"

#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c);       \
            return 1;                                                                    \
        }                                                                                \
    } while (0)

static const uint64_t MiB = 1ULL << 20;

int main(void) {
    BbMemSample a, b;
    CHECK(bbgpu_mem_sample(&a, getpid(), 0, 0));
    CHECK(a.free_bytes > 0 && a.self_footprint > 0 && a.self_resident > 0 && a.malloc_in_use > 0);
    CHECK(a.game_footprint > 0 && a.game_resident > 0); /* our own pid through proc_pid_rusage */
    CHECK(a.guest_resident == 0 && a.guest_shared == 0);

    /* Touched heap memory shows in the footprint and the malloc zones. */
    const size_t heap = 64 * MiB;
    volatile unsigned char* p = malloc(heap);
    CHECK(p != NULL);
    for (size_t i = 0; i < heap; i += 4096) p[i] = (unsigned char)(i >> 12 | 1);
    CHECK(bbgpu_mem_sample(&b, -1, 0, 0));
    CHECK(b.self_footprint >= a.self_footprint + 60 * MiB);
    CHECK(b.malloc_in_use >= a.malloc_in_use + 60 * MiB);
    CHECK(b.game_footprint == 0);

    /* Another process (the game, in the GPU host). */
    const pid_t child = fork();
    if (child == 0) {
        pause();
        _exit(0);
    }
    CHECK(child > 0);
    const int child_ok = bbgpu_mem_sample(&b, child, 0, 0);
    kill(child, SIGKILL);
    waitpid(child, NULL, 0);
    CHECK(child_ok && b.game_footprint > 0);

    /* A private region and a named entry (shared) in a test guest range. */
    const mach_vm_address_t lo = 0x7000000000ULL, hi = 0x7200000000ULL;
    mach_vm_address_t priv = lo;
    CHECK(mach_vm_allocate(mach_task_self(), &priv, 32 * MiB, VM_FLAGS_FIXED) == KERN_SUCCESS);
    memset((void*)priv, 1, 8 * MiB);
    memory_object_size_t entry_size = 32 * MiB;
    mach_port_t entry = MACH_PORT_NULL;
    CHECK(mach_make_memory_entry_64(mach_task_self(), &entry_size, 0,
                                    VM_PROT_READ | VM_PROT_WRITE | MAP_MEM_NAMED_CREATE, &entry,
                                    MACH_PORT_NULL) == KERN_SUCCESS);
    mach_vm_address_t shared = lo + 0x100000000ULL;
    CHECK(mach_vm_map(mach_task_self(), &shared, 32 * MiB, 0, VM_FLAGS_FIXED, entry, 0, FALSE,
                      VM_PROT_READ | VM_PROT_WRITE, VM_PROT_READ | VM_PROT_WRITE,
                      VM_INHERIT_NONE) == KERN_SUCCESS);
    memset((void*)shared, 1, 4 * MiB);
    CHECK(bbgpu_mem_sample(&b, -1, lo, hi));
    CHECK(b.guest_resident >= 12 * MiB && b.guest_resident <= 16 * MiB);
    CHECK(b.guest_shared >= 4 * MiB && b.guest_shared < 8 * MiB);

    /* The line itself. */
    BbMemSample now = {0}, prev = {0};
    now.free_bytes = 140 * MiB;
    now.compressor_bytes = 4505 * MiB;
    now.swap_used_bytes = 2560 * MiB;
    prev.decompressed_bytes = 1000 * MiB;
    now.decompressed_bytes = 1425 * MiB; /* 425 MiB in 5 s */
    now.game_footprint = 3277 * MiB;
    now.game_resident = 512 * MiB;
    now.self_footprint = 5018 * MiB;
    now.self_resident = 1024 * MiB;
    now.malloc_in_use = 870 * MiB;
    now.guest_resident = 1741 * MiB;
    now.guest_shared = 1741 * MiB;
    char line[512];
    bbgpu_mem_format(line, sizeof line, &now, &prev, 5.0, 1300 * MiB, 860 * MiB, 12, 3);
    const char* expected =
        "Memory: Mac free 0.14 GB, compressor 4.4 GB, swap 2.5 GB, decompressed 85 MB/s; game 3.2 GB "
        "(0.5 resident); host 4.9 GB (1.0 resident): images 1.27 GB, buffers 0.84 GB, malloc 0.85 GB, "
        "guest view 1.7 GB (1.7 shared); images evicted 12, written back 3";
    if (strcmp(line, expected) != 0) {
        fprintf(stderr, "got      %s\nexpected %s\n", line, expected);
        return 1;
    }
    bbgpu_mem_format(line, sizeof line, &now, NULL, 5.0, 0, 0, 0, 0);
    CHECK(strstr(line, "decompressed 0 MB/s") != NULL);
    printf("memory sample tests passed\n");
    return 0;
}
