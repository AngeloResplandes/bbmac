// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: the system's memory pressure for the texture collector (GPU host;
// docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md, Part 1).
// BB_MEMORY_PRESSURE: 1 on, 0 off (default: kDefaultOn), warn / critical: on, starting at that
// level (a test of the reaction; the system's next event replaces it).
#pragma once

#include <cstring>
#include <dispatch/dispatch.h>

namespace BbMemoryPressure {

/// Off until the A/B (plan 2026-12-08-m5-memory-footprint, Task 8).
constexpr bool kDefaultOn = false;

/// 0 normal, 1 warning, 2 critical, from a DISPATCH_SOURCE_TYPE_MEMORYPRESSURE event's data.
constexpr int LevelFromFlags(unsigned long flags) {
    return (flags & DISPATCH_MEMORYPRESSURE_CRITICAL) ? 2
           : (flags & DISPATCH_MEMORYPRESSURE_WARN)   ? 1
                                                       : 0;
}

/// BB_MEMORY_PRESSURE's value (nullptr when unset) -> -1 off, else the starting level (0-2).
inline int StartLevel(const char* env, bool default_on = kDefaultOn) {
    if (env == nullptr || *env == '\0') {
        return default_on ? 0 : -1;
    }
    if (std::strcmp(env, "0") == 0) {
        return -1;
    }
    if (std::strcmp(env, "warn") == 0) {
        return 1;
    }
    if (std::strcmp(env, "critical") == 0) {
        return 2;
    }
    return 0;
}

/// Starts listening once (later calls do nothing); logs whether the reaction is on.
void Start();
/// The latest level: 0 normal (also when off), 1 warning, 2 critical.
int Level();

} // namespace BbMemoryPressure
