// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
#include "bbport_memory_pressure.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <malloc/malloc.h>

namespace BbMemoryPressure {
namespace {

std::atomic<int> level{0};

void OnEvent(void* context) {
    const auto source = static_cast<dispatch_source_t>(context);
    const int next = LevelFromFlags(dispatch_source_get_data(source));
    level.store(next, std::memory_order_relaxed);
    if (next == 2) {
        malloc_zone_pressure_relief(nullptr, 0);
    }
}

} // namespace

void Start() {
    static const bool started = [] {
        const int start = StartLevel(std::getenv("BB_MEMORY_PRESSURE"));
        if (start < 0) {
            std::printf("Memory pressure reaction: off\n");
            return false;
        }
        dispatch_source_t source = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
            DISPATCH_MEMORYPRESSURE_NORMAL | DISPATCH_MEMORYPRESSURE_WARN |
                DISPATCH_MEMORYPRESSURE_CRITICAL,
            dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
        if (source == nullptr) {
            std::printf("Memory pressure reaction: no dispatch source\n");
            return false;
        }
        level.store(start, std::memory_order_relaxed);
        dispatch_set_context(source, source);
        dispatch_source_set_event_handler_f(source, OnEvent);
        dispatch_activate(source); // never released: it lives as long as the process
        std::printf("Memory pressure reaction: on%s\n",
                    start == 2 ? " (starting at critical)" : start == 1 ? " (starting at warning)" : "");
        return true;
    }();
    (void)started;
}

int Level() {
    return level.load(std::memory_order_relaxed);
}

} // namespace BbMemoryPressure
