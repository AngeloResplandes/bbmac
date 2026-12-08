// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: the Mac's memory and this process's, for the GPU host's Memory line (BB_FRAME_STATS=1;
// docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md). Header-only C for the GPU
// library (C++) and tests/test_memory_sample.c, on arm64 and under Rosetta.
#pragma once

#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <malloc/malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>

typedef struct BbMemSample {
    uint64_t free_bytes;         /* the Mac: free memory */
    uint64_t compressor_bytes;   /* memory the compressor occupies */
    uint64_t swap_used_bytes;
    uint64_t decompressed_bytes; /* decompressed since boot */
    uint64_t self_footprint, self_resident;
    uint64_t game_footprint, game_resident; /* 0 without a game pid or when it cannot be read */
    uint64_t malloc_in_use;                 /* this process's malloc zones */
    uint64_t guest_resident, guest_shared;  /* resident in [guest_min, guest_max), and in shared regions */
} BbMemSample;

/* Fills *s. game_pid <= 0: no game fields. guest_max <= guest_min: no guest walk (it visits every
   region of the range: call it at most every few seconds). Returns 1 when every source answered. */
static inline int bbgpu_mem_sample(BbMemSample* s, int game_pid, uint64_t guest_min, uint64_t guest_max) {
    memset(s, 0, sizeof *s);
    int ok = 1;
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    mach_port_t host = mach_host_self();
    if (host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
        /* The host counts kernel pages (16 KB), under Rosetta too (where vm_page_size is 4 KB). */
        const uint64_t page = vm_kernel_page_size;
        s->free_bytes = (uint64_t)vm.free_count * page;
        s->compressor_bytes = (uint64_t)vm.compressor_page_count * page;
        s->decompressed_bytes = (uint64_t)vm.decompressions * page;
    } else {
        ok = 0;
    }
    mach_port_deallocate(mach_task_self(), host);
    struct xsw_usage swap;
    size_t len = sizeof swap;
    if (sysctlbyname("vm.swapusage", &swap, &len, NULL, 0) == 0) {
        s->swap_used_bytes = swap.xsu_used;
    } else {
        ok = 0;
    }
    task_vm_info_data_t task;
    count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&task, &count) == KERN_SUCCESS) {
        s->self_footprint = task.phys_footprint;
        s->self_resident = task.resident_size;
    } else {
        ok = 0;
    }
    if (game_pid > 0) {
        /* Not task_for_pid: refused for a process that is not our child without entitlements. */
        struct rusage_info_v4 usage;
        if (proc_pid_rusage(game_pid, RUSAGE_INFO_V4, (rusage_info_t*)&usage) == 0) {
            s->game_footprint = usage.ri_phys_footprint;
            s->game_resident = usage.ri_resident_size;
        } else {
            ok = 0;
        }
    }
    malloc_statistics_t heap;
    malloc_zone_statistics(NULL, &heap);
    s->malloc_in_use = heap.size_in_use;
    if (guest_max > guest_min) {
        /* Region counts are in this process's pages (4 KB under Rosetta, 16 KB on arm64). */
        const uint64_t page = vm_page_size;
        mach_vm_address_t address = guest_min;
        for (;;) {
            mach_vm_size_t size = 0;
            vm_region_extended_info_data_t info;
            mach_msg_type_number_t info_count = VM_REGION_EXTENDED_INFO_COUNT;
            mach_port_t object = MACH_PORT_NULL;
            if (mach_vm_region(mach_task_self(), &address, &size, VM_REGION_EXTENDED_INFO,
                               (vm_region_info_t)&info, &info_count, &object) != KERN_SUCCESS ||
                address >= guest_max) {
                break;
            }
            const uint64_t bytes = (uint64_t)info.pages_resident * page;
            s->guest_resident += bytes;
            /* A Mach named entry mapped here (the game's guest memory) reads as true-shared. */
            if (info.share_mode == SM_SHARED || info.share_mode == SM_TRUESHARED ||
                info.share_mode == SM_SHARED_ALIASED) {
                s->guest_shared += bytes;
            }
            address += size;
        }
    }
    return ok;
}

/* The Memory line, without a newline. prev: the previous sample (NULL: 0 MB/s decompressed),
   seconds since it. images / buffers: the texture collector's usage and Metal's resident buffers;
   evicted / written_back: images the collector freed and copied back to guest memory since the
   last line. */
static inline int bbgpu_mem_format(char* buf, size_t size, const BbMemSample* now,
                                   const BbMemSample* prev, double seconds, uint64_t images,
                                   uint64_t buffers, uint64_t evicted, uint64_t written_back) {
    const double gb = 1073741824.0, mb = 1048576.0;
    double rate = 0;
    if (prev && seconds > 0 && now->decompressed_bytes >= prev->decompressed_bytes) {
        rate = (double)(now->decompressed_bytes - prev->decompressed_bytes) / mb / seconds;
    }
    return snprintf(buf, size,
                    "Memory: Mac free %.2f GB, compressor %.1f GB, swap %.1f GB, decompressed %.0f MB/s; "
                    "game %.1f GB (%.1f resident); host %.1f GB (%.1f resident): images %.2f GB, "
                    "buffers %.2f GB, malloc %.2f GB, guest view %.1f GB (%.1f shared); "
                    "images evicted %llu, written back %llu",
                    now->free_bytes / gb, now->compressor_bytes / gb, now->swap_used_bytes / gb, rate,
                    now->game_footprint / gb, now->game_resident / gb, now->self_footprint / gb,
                    now->self_resident / gb, images / gb, buffers / gb, now->malloc_in_use / gb,
                    now->guest_resident / gb, now->guest_shared / gb, (unsigned long long)evicted,
                    (unsigned long long)written_back);
}
