# M5 memory footprint, Milestones 0-1: implementation plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Measure where a 16 GB Mac's memory goes during play, then cap the texture cache and make it react to the system's memory pressure, so the route holds 60 FPS beside a browser.

**Architecture:** Milestone 0 adds a reproducible memory load (`tools/mem_ballast`, `BALLAST_GB` in `tools/m5_pass.sh`), a per-window `Memory:` line from the GPU host (`host/bbgpu_memory.h`, printed in `driver.cpp`), its summary in `tools/stall_report.py`, and a baseline. Milestone 1 moves the texture collector's marks into pure functions (`gpu/shim/bbport_image_budget.h`), adds an image cap from physical memory (`BB_IMAGE_BUDGET_MB`) and a `DISPATCH_SOURCE_TYPE_MEMORYPRESSURE` reaction (`gpu/shim/bbport_memory_pressure.*`). Both stay off until a bracketed A/B with the ballast picks the defaults.

**Tech Stack:** C11 (Mach VM, libproc, malloc zones), C++20 (shadPS4-derived GPU library, libdispatch), Python 3 unittest, bash 3.2 (`/bin/bash` on this Mac: no bash-4 features in scripts).

Spec: `docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md`. Milestones 2-3 (GPU host leftovers, reduced textures) get their own plan after Task 9's measurements.

## Global Constraints

- Branch `perf-m5-stalls`. One commit per task (more if a task says so). Never push or merge unasked.
- Each change sits behind an environment variable or a setting, and becomes the default only if the route with the ballast improves in two passes, each between reference passes, without the route without ballast getting worse.
- Results go to `docs/FINDINGS.md`. Stop as soon as the goal is met: with the reference ballast (3 GB unless Task 5 picks another), route FPS median ≥ 58 and at most 5 Frame stats windows under 57, and the user's ~30-minute session with a browser open holds the same.
- Scratch `BB_DATA_DIR` only (`tools/m5_pass.sh` does this); never run anything against `~/Library/Application Support/Bloodborne`.
- Never attach lldb/debugserver to the Rosetta (x86-64) process. Never send signals to guest threads.
- No builds and no `scripts/macos/package_app.sh` while the game runs.
- Never commit game files, `out/`, `deps/`, or the `gpu/third_party/fsr-vulkan` submodule change.
- `BB_GAME_DIR` is given only on the command line (the controller supplies it), never written into a committed file.
- Code, comments, commit messages and docs in English. New files start with the two SPDX lines (`// SPDX-FileCopyrightText: Copyright 2026 Mark Hall`, `// SPDX-License-Identifier: GPL-2.0-or-later`; `#` comments in scripts).
- The Memory line's format is exactly what `bbgpu_mem_format` (Task 2) prints; `tools/stall_report.py` (Task 4) parses that format.
- Passes: `tools/m5_pass.sh` with about 90 s between passes, the Mac otherwise idle (browser and heavy apps closed: the ballast stands in for them; the Claude app may stay open).

## Decisions taken while planning (the spec is updated to match)

- The game's footprint is read with `proc_pid_rusage(RUSAGE_INFO_V4)` only: `task_for_pid` is refused for a non-child process without entitlements.
- "images" in the Memory line is the collector's usage (`BbStats::gc_used_bytes`: Metal allocated minus resident buffers, which is what the marks compare); "buffers" is `BbStats::gc_resident_bytes`.
- Shared or copied guest memory is read directly: the GPU host's guest-range regions' `share_mode` (a Mach named entry reads `SM_TRUESHARED`, checked on this Mac on arm64 and under Rosetta). The Memory line prints `guest view X GB (Y shared)`.
- Evictions and write-backs per window go on the Memory line (`images evicted N, written back M`), not on the Frame stats line.
- `BB_MEMORY_PRESSURE` is off by default until the A/B (rule above); `=1` on, `=0` off, `=warn`/`=critical` on and starting at that level (a test of the reaction).
- Cap candidates are 2048 / 2560 / 3072 MiB (collect marks 1434 / 1792 / 2150 MiB): the collector's usage was ~2.0 GB on the route and 2.5 GB after 12 minutes of play, so 1.5 GB would evict constantly.
- Measured on this Mac: host VM statistics count 16 KB kernel pages under Rosetta too (`vm_kernel_page_size`), while region page counts use the process's own page size (`vm_page_size`, 4 KB under Rosetta).

## File structure

| File | Responsibility |
|---|---|
| `tools/mem_ballast.c` (new) | The memory load: N GB, half-random pages, rotating rewrite, exits with its parent |
| `tests/test_mem_ballast.py` (new) | mem_ballast behaviour, m5_pass.sh `BALLAST_GB` validation |
| `tools/m5_pass.sh` | `BALLAST_GB=N` starts/stops the ballast around a pass |
| `host/bbgpu_memory.h` (new) | Header-only C: `BbMemSample`, `bbgpu_mem_sample`, `bbgpu_mem_format` |
| `tests/test_memory_sample.c` (new) | The sampler and formatter on arm64 and x86-64 |
| `gpu/shim/bbport_toggles.h` | `BbStats::gc_writebacks` |
| `gpu/shadps4/core/libraries/videoout/driver.cpp` | Prints the Memory line once per Frame stats window (GPU host only) |
| `tools/stall_report.py`, `tests/test_stall_report.py` | Memory summary and decompression-vs-FPS |
| `gpu/shim/bbport_image_budget.h` (new) | Pure: `Compute` (marks, image cap), `Squeeze` (pressure), `DefaultCap` |
| `tests/test_image_budget.cpp` (new) | Marks, cap, squeeze, pressure flag/env parsing |
| `gpu/shim/bbport_memory_pressure.{h,cpp}` (new) | The dispatch memory-pressure source; `LevelFromFlags`, `StartLevel` |
| `gpu/shadps4/video_core/texture_cache/texture_cache.{h,cpp}` | Uses the budget functions; applies the pressure level; logs |
| `build_macos.sh` | Builds `out/mem_ballast`; runs the new tests |
| `docs/FINDINGS.md` | Baseline, A/B results, sessions |

---

## Milestone 0: the load and the accounting

### Task 1: mem_ballast and BALLAST_GB

**Files:**
- Create: `tools/mem_ballast.c`
- Create: `tests/test_mem_ballast.py`
- Modify: `tools/m5_pass.sh`
- Modify: `build_macos.sh` (after the `out/bb-probe` build, ~line 66; the Python suites loop, ~line 130)

**Interfaces:**
- Produces: `out/mem_ballast <GB>` (arm64): prints `ready <bytes>\n` once filled; exit 0 on SIGTERM/SIGINT/parent exit; exit 2 with `usage: mem_ballast <GB> (0 < GB <= 64)` on stderr for bad arguments.
- Produces: `BALLAST_GB=N tools/m5_pass.sh <name> <route|stand> [VAR=value ...]` (environment variable, not an argument); writes `out/perf/<name>.ballast`; bad values exit 2 with `bad BALLAST_GB '<value>' (a number of GB)`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_mem_ballast.py`:

```python
"""tools/mem_ballast.c and m5_pass.sh's BALLAST_GB (run: PYTHONPATH=tests python3 -m unittest test_mem_ballast;
build_macos.sh builds out/mem_ballast first)."""
import os
import signal
import subprocess
import time
import unittest

from paths import ROOT

BALLAST = ROOT / 'out' / 'mem_ballast'
MiB = 1 << 20


def rss_bytes(pid):
    out = subprocess.run(['ps', '-o', 'rss=', '-p', str(pid)], capture_output=True, text=True).stdout.strip()
    return int(out) * 1024 if out else 0


def alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    return True


@unittest.skipUnless(BALLAST.exists(), 'out/mem_ballast not built (bash build_macos.sh)')
class MemBallast(unittest.TestCase):
    def test_fills_and_stops_on_sigterm(self):
        p = subprocess.Popen([str(BALLAST), '0.25'], stdout=subprocess.PIPE, text=True)
        try:
            line = p.stdout.readline()
            self.assertEqual(line, f'ready {256 * MiB}\n')
            rss = rss_bytes(p.pid)
            self.assertGreater(rss, 200 * MiB)
            self.assertLess(rss, 320 * MiB)
            p.send_signal(signal.SIGTERM)
            self.assertEqual(p.wait(timeout=5), 0)
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()

    def test_exits_when_its_parent_does(self):
        parent = subprocess.Popen(['/bin/bash', '-c', f'"{BALLAST}" 0.0625 & echo $!; wait'],
                                  stdout=subprocess.PIPE, text=True)
        pid = int(parent.stdout.readline())
        try:
            self.assertTrue(parent.stdout.readline().startswith('ready '))
            parent.kill()
            parent.wait()
            deadline = time.monotonic() + 5
            while alive(pid) and time.monotonic() < deadline:
                time.sleep(0.1)
            self.assertFalse(alive(pid))
        finally:
            if alive(pid):
                os.kill(pid, signal.SIGKILL)

    def test_rejects_bad_sizes(self):
        for args in ([], ['0'], ['-1'], ['abc'], ['65'], ['1', '2']):
            with self.subTest(args=args):
                r = subprocess.run([str(BALLAST), *args], capture_output=True, text=True)
                self.assertEqual(r.returncode, 2)
                self.assertIn('usage: mem_ballast', r.stderr)


class M5PassBallast(unittest.TestCase):
    def test_rejects_a_bad_size(self):
        env = dict(os.environ, BALLAST_GB='1.5x')
        env.pop('BB_GAME_DIR', None)
        r = subprocess.run(['/bin/bash', str(ROOT / 'tools' / 'm5_pass.sh'), 'x', 'route'],
                           capture_output=True, text=True, env=env)
        self.assertEqual(r.returncode, 2)
        self.assertIn("bad BALLAST_GB '1.5x' (a number of GB)", r.stderr)


if __name__ == '__main__':
    unittest.main()
```

- [ ] **Step 2: Run it to verify it fails**

Run: `cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port && PYTHONPATH=tests python3 -m unittest test_mem_ballast -v 2>&1 | tail -6`
Expected: the `MemBallast` tests are skipped (`out/mem_ballast not built`); `M5PassBallast.test_rejects_a_bad_size` FAILS (exit 1 with "set BB_GAME_DIR", not 2).

- [ ] **Step 3: Write mem_ballast**

Create `tools/mem_ballast.c`:

```c
// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// mem_ballast <GB>: a reproducible stand-in for a browser's memory beside the game
// (docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md; tools/m5_pass.sh BALLAST_GB=N).
// Allocates <GB> gigabytes and writes every page (half random bytes, half zeros: the compressor
// gets about 2:1, like a browser's heap), prints "ready <bytes>", then rewrites a rotating 1/64 of
// the pages every second so they stay in use. Exits on SIGTERM or SIGINT, and when its parent
// process exits (checked every second). Built arm64 by build_macos.sh as out/mem_ballast.
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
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
    char* end = NULL;
    const double gb = argc == 2 ? strtod(argv[1], &end) : 0;
    if (argc != 2 || end == argv[1] || *end != '\0' || !(gb > 0) || gb > 64) {
        fprintf(stderr, "usage: mem_ballast <GB> (0 < GB <= 64)\n");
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
    printf("ready %zu\n", bytes);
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
```

- [ ] **Step 4: Build it from build_macos.sh and run its tests there**

In `build_macos.sh`, right after the line `echo "Built $PWD/out/bb-probe"`, add:

```bash
# The memory ballast for the M5 memory passes (tools/mem_ballast.c, tools/m5_pass.sh BALLAST_GB).
/usr/bin/clang -arch arm64 -mmacosx-version-min=$MACOSX_DEPLOYMENT_TARGET -std=c11 -O2 -g -Wall -Wextra -Werror \
    tools/mem_ballast.c -o out/mem_ballast
```

In the `--test` section's Python suites loop, append `test_mem_ballast` after `test_stall_report`:

```bash
            test_effect_time test_foliage_time test_crash_guards test_fov test_mods test_stall_report test_mem_ballast; do
```

- [ ] **Step 5: Add BALLAST_GB to m5_pass.sh**

In `tools/m5_pass.sh` apply exactly this change (validated with `/bin/bash` 3.2):

```diff
 # Exit status is the run's (the stall report is always printed).
+# BALLAST_GB=N (environment, not an argument): out/mem_ballast holds N GB beside the game for the
+#        whole pass, a reproducible stand-in for a browser
+#        (docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md). Build it with build_macos.sh.
 # Profile: 1920x1080, MetalFX Performance. Extra VAR=value pairs go to the game (A/B switches).
@@
         exit 2
     fi
 done
+ballast=${BALLAST_GB:-0}
+if [[ ! $ballast =~ ^[0-9]+(\.[0-9]+)?$ ]]; then
+    echo "bad BALLAST_GB '$ballast' (a number of GB)" >&2
+    exit 2
+fi
 : "${BB_GAME_DIR:?set BB_GAME_DIR to the game folder}"
@@
 texture_compression=1
 EOT
+ballast_pid=
+if awk -v gb="$ballast" 'BEGIN { exit !(gb > 0) }'; then
+    if [[ ! -x out/mem_ballast ]]; then
+        echo "out/mem_ballast missing: run bash build_macos.sh" >&2
+        exit 2
+    fi
+    out/mem_ballast "$ballast" > "$P/$name.ballast" &
+    ballast_pid=$!
+    trap 'kill "$ballast_pid" 2>/dev/null || true' EXIT
+    for _ in $(seq 240); do
+        grep -q '^ready ' "$P/$name.ballast" && break
+        if ! kill -0 "$ballast_pid" 2>/dev/null; then
+            echo "mem_ballast exited before it was ready" >&2
+            exit 1
+        fi
+        sleep 0.5
+    done
+    if ! grep -q '^ready ' "$P/$name.ballast"; then
+        echo "mem_ballast not ready after 120 s" >&2
+        exit 1
+    fi
+    echo "Ballast: $ballast GB"
+fi
 status=0
 env BB_DATA_DIR="$data" BB_USER_DIR="$data/user" BB_SAVE_DIR="$data/user/savedata" BB_CONFIG="$P/$name.ini" \
     BB_BENCH_OUT="$P/$name.csv" BB_FRAME_STATS=1 BB_MODS_ENABLED=0 BB_PATCHES_DIR="$P/no-patches" \
     "${mode[@]}" "$@" bash run.sh > "$P/$name.log" 2>&1 || status=$?
+if [[ -n $ballast_pid ]]; then
+    kill "$ballast_pid" 2>/dev/null || true
+    wait "$ballast_pid" 2>/dev/null || true
+fi
 grep -E '^Benchmark: (done|failed)' "$P/$name.log" | tail -1 || true
```

The ballast's parent is the m5_pass.sh shell, so a killed pass also ends the ballast within a second.

- [ ] **Step 6: Build the ballast and run the tests**

Run (game not running):
```bash
cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port
/usr/bin/clang -arch arm64 -mmacosx-version-min=15.0 -std=c11 -O2 -g -Wall -Wextra -Werror tools/mem_ballast.c -o out/mem_ballast
PYTHONPATH=tests python3 -m unittest test_mem_ballast -v 2>&1 | tail -4
/bin/bash -n tools/m5_pass.sh && echo syntax ok
```
Expected: `Ran 4 tests ... OK` (none skipped), `syntax ok`.

- [ ] **Step 7: Commit**

```bash
git add tools/mem_ballast.c tests/test_mem_ballast.py tools/m5_pass.sh build_macos.sh
git commit -m "perf: memory ballast for M5 passes (BALLAST_GB in m5_pass.sh)"
```

### Task 2: the memory sampler and the Memory line's format

**Files:**
- Create: `host/bbgpu_memory.h`
- Create: `tests/test_memory_sample.c`
- Modify: `build_macos.sh` (`--test` section, after the `fault-wait-test` lines, ~line 148)

**Interfaces:**
- Produces (header-only C, usable from C++):
  - `typedef struct BbMemSample { uint64_t free_bytes, compressor_bytes, swap_used_bytes, decompressed_bytes, self_footprint, self_resident, game_footprint, game_resident, malloc_in_use, guest_resident, guest_shared; } BbMemSample;`
  - `static inline int bbgpu_mem_sample(BbMemSample* s, int game_pid, uint64_t guest_min, uint64_t guest_max);` returns 1 when every source answered; `game_pid <= 0` skips the game; `guest_max <= guest_min` skips the guest walk.
  - `static inline int bbgpu_mem_format(char* buf, size_t size, const BbMemSample* now, const BbMemSample* prev, double seconds, uint64_t images, uint64_t buffers, uint64_t evicted, uint64_t written_back);` (snprintf's return).

- [ ] **Step 1: Write the failing test**

Create `tests/test_memory_sample.c`:

```c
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
```

- [ ] **Step 2: Run it to verify it fails**

Run: `cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port && /usr/bin/clang -arch x86_64 -arch arm64 -mmacosx-version-min=15.0 -std=c11 -O2 -g -Wall -Wextra -Werror -I. tests/test_memory_sample.c -o out/memory-sample-test`
Expected: FAIL: `'host/bbgpu_memory.h' file not found`.

- [ ] **Step 3: Write the header**

Create `host/bbgpu_memory.h`:

```c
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
```

- [ ] **Step 4: Run the test on both architectures**

Run:
```bash
/usr/bin/clang -arch x86_64 -arch arm64 -mmacosx-version-min=15.0 -std=c11 -O2 -g -Wall -Wextra -Werror -I. tests/test_memory_sample.c -o out/memory-sample-test
arch -x86_64 out/memory-sample-test && arch -arm64 out/memory-sample-test
```
Expected: `memory sample tests passed` twice.

- [ ] **Step 5: Run it from build_macos.sh**

In `build_macos.sh`, right after the two `arch -... out/fault-wait-test` lines, add:

```bash
    # The GPU host's Memory line (host/bbgpu_memory.h), both architectures.
    /usr/bin/clang -arch x86_64 -arch arm64 -mmacosx-version-min=$MACOSX_DEPLOYMENT_TARGET -std=c11 -O2 -g \
        -Wall -Wextra -Werror -I. tests/test_memory_sample.c -o out/memory-sample-test
    arch -x86_64 out/memory-sample-test
    arch -arm64 out/memory-sample-test
```

- [ ] **Step 6: Commit**

```bash
git add host/bbgpu_memory.h tests/test_memory_sample.c build_macos.sh
git commit -m "perf: memory sampler and Memory line format (host/bbgpu_memory.h)"
```

### Task 3: print the Memory line from the GPU host

**Files:**
- Modify: `gpu/shim/bbport_toggles.h` (BbStats, beside `gc_used_bytes`, ~line 160)
- Modify: `gpu/shadps4/video_core/texture_cache/texture_cache.cpp` (`clean_up` lambda, `++gc_downloads;`, ~line 1293)
- Modify: `gpu/shadps4/core/libraries/videoout/driver.cpp` (includes; after the "GPU memory detail" block, ~line 925)

**Interfaces:**
- Consumes: `bbgpu_mem_sample`, `bbgpu_mem_format` (Task 2); `BbSplit::Host()`, `BbSplit::Shared()` (`gpu/shim/bbport_split.h`); `BbGpuShared::game_pid`, `BBGPU_GUEST_MIN`/`BBGPU_GUEST_MAX` (`host/bbgpu_shared.h`).
- Produces: `BbStats::gc_writebacks` (`std::atomic<std::uint64_t>`, images copied back before eviction; the Memory line takes it with `exchange(0)`). One `Memory: ...; sampled in X.X ms` line per Frame stats window, GPU host only.

- [ ] **Step 1: Count write-backs**

In `gpu/shim/bbport_toggles.h`, after the line `inline std::atomic<std::uint64_t> gc_used_bytes{0}, gc_trigger_bytes{0}, gc_freed_images{0};`, add:

```cpp
/// Images the collector copied back to guest memory before freeing them (GPU-written ones).
inline std::atomic<std::uint64_t> gc_writebacks{0};
```

In `texture_cache.cpp`, in the `clean_up` lambda, change

```cpp
            DownloadImageMemory(image_id, true);
            ++gc_downloads;
```

to

```cpp
            DownloadImageMemory(image_id, true);
            ++gc_downloads;
            BbStats::gc_writebacks.fetch_add(1, std::memory_order_relaxed);
```

(the other `DownloadImageMemory(image_id, true);` near line 68 is not in the collector: leave it).

- [ ] **Step 2: Print the line**

In `driver.cpp`, add after `#include "bbport_toggles.h"`:

```cpp
#include "bbport_split.h"
#include "host/bbgpu_memory.h"
```

Then, right after the closing `}` of the block that prints "GPU memory detail" and calls `BbArenaRuns::PrintStats();` (and before the `// bbport: lazy texture usages` comment), add:

```cpp
            // bbport: the Mac's memory and both processes' (host/bbgpu_memory.h): paging is what
            // slowed the 16 GB M5 (docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md).
            // GPU host only: it reads the game's footprint by pid and walks its own guest view.
            if (BbSplit::Host()) {
                static BbMemSample previous{};
                static bool have_previous = false;
                static auto previous_time = std::chrono::steady_clock::now();
                static u64 previous_freed = 0;
                const BbGpuShared* shared = BbSplit::Shared();
                const auto started = std::chrono::steady_clock::now();
                BbMemSample sample{};
                bbgpu_mem_sample(&sample, shared ? shared->game_pid : 0, BBGPU_GUEST_MIN,
                                 BBGPU_GUEST_MAX);
                const auto sampled = std::chrono::steady_clock::now();
                const u64 freed = BbStats::gc_freed_images.load();
                char line[512];
                bbgpu_mem_format(line, sizeof line, &sample, have_previous ? &previous : nullptr,
                                 std::chrono::duration<double>(sampled - previous_time).count(),
                                 BbStats::gc_used_bytes.load(), BbStats::gc_resident_bytes.load(),
                                 freed - previous_freed, BbStats::gc_writebacks.exchange(0));
                std::printf("%s; sampled in %.1f ms\n", line,
                            std::chrono::duration<double, std::milli>(sampled - started).count());
                previous = sample;
                have_previous = true;
                previous_time = sampled;
                previous_freed = freed;
            }
```

- [ ] **Step 3: Build**

Game not running. Run: `cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port && bash build_macos.sh 2>&1 | tail -3`
Expected: ends with `Built .../out/bbgpu-host and out/bbgpu-host-macos27 (arm64, ...)`; no compiler errors.

- [ ] **Step 4: Smoke pass**

Run (about 2 minutes; the controller gives `BB_GAME_DIR`):
```bash
BB_GAME_DIR=<game folder> tools/m5_pass.sh mem-smoke stand > /dev/null 2>&1; echo "exit $?"
grep -c 'Memory: Mac free' out/perf/mem-smoke.log
grep 'Memory: Mac free' out/perf/mem-smoke.log | tail -2
grep -o 'sampled in [0-9.]* ms' out/perf/mem-smoke.log | sort -t' ' -k3 -n | tail -1
```
Expected: `exit 0`; at least 5 Memory lines; `game` and `host` non-zero, `guest view` non-zero; the slowest `sampled in` under 2.0 ms. If it is 2.0 ms or more, report DONE_WITH_CONCERNS with the numbers (the walk would then show as a spike every 5 s and must move off the printing thread).

- [ ] **Step 5: Commit**

```bash
git add gpu/shim/bbport_toggles.h gpu/shadps4/video_core/texture_cache/texture_cache.cpp gpu/shadps4/core/libraries/videoout/driver.cpp
git commit -m "perf: GPU host prints a Memory line per Frame stats window"
```

### Task 4: memory summary in stall_report

**Files:**
- Modify: `tools/stall_report.py`
- Modify: `tests/test_stall_report.py`

**Interfaces:**
- Consumes: the Memory line format (Task 2).
- Produces: `parse_memory(line) -> dict | None` (keys `free, compressor, swap, decompressed, game, game_resident, host, host_resident, images, buffers, malloc, guest, guest_shared, evicted, written_back`, floats); `memory_summary(memory, pairs) -> list[str]`; `report()` appends the summary when Memory lines exist.

- [ ] **Step 1: Write the failing tests**

In `tests/test_stall_report.py`, after the `PREFIX = ...` line, add:

```python


def memory_line(free, decompressed, images=1.27, evicted=0, written=0):
    """A Memory line as host/bbgpu_memory.h bbgpu_mem_format prints it."""
    return (f"Memory: Mac free {free:.2f} GB, compressor 4.4 GB, swap 2.5 GB, decompressed {decompressed} MB/s; "
            f"game 3.2 GB (0.5 resident); host 4.9 GB (1.0 resident): images {images:.2f} GB, buffers 0.84 GB, "
            f"malloc 0.85 GB, guest view 1.7 GB (1.7 shared); images evicted {evicted}, written back {written}")
```

and, inside `StallReportTest` after `test_report`, add:

```python
    def test_parse_memory(self):
        m = stall_report.parse_memory(PREFIX + memory_line(0.13, 85, evicted=12, written=3))
        self.assertEqual((m['free'], m['compressor'], m['swap'], m['decompressed']), (0.13, 4.4, 2.5, 85))
        self.assertEqual((m['game'], m['game_resident'], m['host'], m['host_resident']), (3.2, 0.5, 4.9, 1.0))
        self.assertEqual((m['images'], m['buffers'], m['malloc'], m['guest'], m['guest_shared']),
                         (1.27, 0.84, 0.85, 1.7, 1.7))
        self.assertEqual((m['evicted'], m['written_back']), (12, 3))
        self.assertIsNone(stall_report.parse_memory(WINDOW))
        self.assertIsNone(stall_report.parse_memory('GPU memory: 6000 MiB allocated'))

    def test_memory_summary(self):
        text = stall_report.report([
            WINDOW, memory_line(0.40, 10),
            WINDOW.replace('60.0 FPS', '45.0 FPS'), memory_line(0.11, 200, images=1.50, evicted=3, written=1),
            PREFIX + WINDOW.replace('60.0 FPS', '58.0 FPS'), PREFIX + memory_line(0.13, 30, evicted=2)])
        self.assertIn('Memory lines: 3', text)
        self.assertIn('  Mac free GB        0.40    0.11    0.13', text)
        self.assertIn('  images GB          1.27    1.50    1.27', text)
        self.assertIn('  decompr. MB/s     10.00  200.00   30.00', text)
        self.assertIn('  images evicted 5, written back 1', text)
        self.assertIn('Decompression vs FPS: busiest 1 windows (>= 200 MB/s) median 45.0 FPS; '
                      'quietest 1 (<= 10 MB/s) median 60.0 FPS', text)

    def test_memory_without_windows(self):
        text = stall_report.report([memory_line(0.40, 10)])
        self.assertIn('Memory lines: 1', text)
        self.assertNotIn('Decompression vs FPS', text)
```

- [ ] **Step 2: Run them to verify they fail**

Run: `cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port && PYTHONPATH=tests python3 -m unittest test_stall_report 2>&1 | tail -3`
Expected: FAILED (errors: `module 'stall_report' has no attribute 'parse_memory'`).

- [ ] **Step 3: Implement**

Apply to `tools/stall_report.py` (validated against the tests above):

```diff
 interval), other_thread (the busiest game thread > 80%), else other.
-docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md
+The GPU host's "Memory:" lines (one per window) get the first, peak (Mac free: lowest) and last of
+each item, and the FPS of the windows with the most and the least decompression.
+docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md,
+docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md
 """
@@
 _OPTIONAL = ('pickup', 'work', 'protect')
 
+# host/bbgpu_memory.h bbgpu_mem_format
+_MEMORY = re.compile(
+    r'Memory: Mac free ([\d.]+) GB, compressor ([\d.]+) GB, swap ([\d.]+) GB, decompressed (\d+) MB/s; '
+    r'game ([\d.]+) GB \(([\d.]+) resident\); host ([\d.]+) GB \(([\d.]+) resident\): images ([\d.]+) GB, '
+    r'buffers ([\d.]+) GB, malloc ([\d.]+) GB, guest view ([\d.]+) GB \(([\d.]+) shared\); '
+    r'images evicted (\d+), written back (\d+)')
+_MEMORY_KEYS = ('free', 'compressor', 'swap', 'decompressed', 'game', 'game_resident', 'host', 'host_resident',
+                'images', 'buffers', 'malloc', 'guest', 'guest_shared', 'evicted', 'written_back')
+_MEMORY_ROWS = (('Mac free GB', 'free', min), ('compressor GB', 'compressor', max), ('swap GB', 'swap', max),
+                ('decompr. MB/s', 'decompressed', max), ('game GB', 'game', max), ('host GB', 'host', max),
+                ('images GB', 'images', max), ('buffers GB', 'buffers', max), ('malloc GB', 'malloc', max),
+                ('guest view GB', 'guest', max), ('guest shared', 'guest_shared', max))
+
 
 def classify(s):
@@
     return s
 
 
+def parse_memory(line):
+    m = _MEMORY.search(line)
+    return dict(zip(_MEMORY_KEYS, map(float, m.groups()))) if m else None
+
+
+def memory_summary(memory, pairs):
+    """memory: parsed Memory lines; pairs: (decompression MB/s, FPS of the same window)."""
+    out = [f'Memory lines: {len(memory)}     first    peak    last  (Mac free: lowest)']
+    for label, key, pick in _MEMORY_ROWS:
+        values = [m[key] for m in memory]
+        out.append(f'  {label:<15} {values[0]:7.2f} {pick(values):7.2f} {values[-1]:7.2f}')
+    out.append(f'  images evicted {sum(m["evicted"] for m in memory):.0f}, '
+               f'written back {sum(m["written_back"] for m in memory):.0f}')
+    if len(pairs) >= 2:
+        ranked = sorted(pairs)
+        q = max(1, len(ranked) // 4)
+        low, high = ranked[:q], ranked[-q:]
+        out.append(f'Decompression vs FPS: busiest {q} windows (>= {high[0][0]:.0f} MB/s) median '
+                   f'{statistics.median(f for _, f in high):.1f} FPS; quietest {q} (<= {low[-1][0]:.0f} MB/s) '
+                   f'median {statistics.median(f for _, f in low):.1f} FPS')
+    return out
+
+
 def report(lines):
-    spikes, fps = [], []
+    spikes, fps, memory, pairs = [], [], [], []
     for line in lines:
@@
         m = re.search(r'Frame stats: ' + _NUM + ' FPS', line)
         if m:
             fps.append(float(m.group(1)))
+            continue
+        mem = parse_memory(line)
+        if mem:
+            memory.append(mem)
+            # The host prints a window's Memory line after its Frame stats line.
+            if fps:
+                pairs.append((mem['decompressed'], fps[-1]))
     out = []
@@
             out.append(f'Fault wait split: host pickup {total["pickup"]:.1f} ms, locks+work {total["work"]:.1f} ms, '
                        f'protect relay {total["protect"]:.1f} ms, reply and game side {rest:.1f} ms')
+    if memory:
+        out.extend(memory_summary(memory, pairs))
     return '\n'.join(out) if out else 'No Frame stats or spike lines (was BB_FRAME_STATS=1 set?)'
```

- [ ] **Step 4: Run the tests**

Run: `PYTHONPATH=tests python3 -m unittest test_stall_report 2>&1 | tail -3` and `python3 tools/stall_report.py out/perf/mem-smoke.log | tail -16`
Expected: `Ran 9 tests ... OK`; the smoke log's report ends with the `Memory lines:` table and a `Decompression vs FPS:` line.

- [ ] **Step 5: Commit**

```bash
git add tools/stall_report.py tests/test_stall_report.py
git commit -m "perf: stall_report summarizes the Memory lines"
```

### Task 5: baseline, shared-or-copy check, package mem0, the user's session (controller)

This task runs the game; the controller does it (no subagent), with the user's cooperation.

- [ ] **Step 1: Full test suite and build**

Game not running. Run: `cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port && bash build_macos.sh --test 2>&1 | tail -5`
Expected: no failures; `out/mem_ballast`, `out/bbgpu-host-macos27` rebuilt.

- [ ] **Step 2: Prepare the Mac**

Ask the user to close the browser and other heavy apps (the Claude app stays open) and to leave the Mac alone for ~25 minutes.

- [ ] **Step 3: Four bracketed route passes**

Write `out/perf/mem0.sh` (scratch, not committed):

```bash
#!/bin/bash
# Milestone 0 baseline: ballast off, 3 GB, 3 GB, off (plan 2026-12-08-m5-memory-footprint, Task 5).
set -u
cd "$(dirname "$0")/../.."
run() { local gb=$1; shift; BALLAST_GB=$gb tools/m5_pass.sh "$@" > "out/perf/$1.report" 2>&1; sleep 90; }
run 0 mem0-off-1 route
run 3 mem0-b3-1 route
run 3 mem0-b3-2 route
run 0 mem0-off-2 route
```

Run in the background: `BB_GAME_DIR=<game folder> bash out/perf/mem0.sh` and wait for its completion notice.

- [ ] **Step 4: Read the passes**

Run: `for n in mem0-off-1 mem0-b3-1 mem0-b3-2 mem0-off-2; do echo "== $n"; cat out/perf/$n.report; done`
Fill a table: FPS median, windows under 57, spikes, Mac free lowest, compressor peak, swap peak, images peak, decompression vs FPS.

- [ ] **Step 5: Pick the reference ballast**

The ballast stands in for the browser if both 3 GB passes have FPS median < 57 or more than 10 windows under 57. If not, run more passes one size at a time, until one size reproduces in two passes:

```bash
BALLAST_GB=4 BB_GAME_DIR=<game folder> tools/m5_pass.sh mem0-b4-1 route   # then mem0-b4-2, then 5, then 6
```

The smallest size that reproduces is the **reference ballast** (B) for Milestone 1 and the goal. If none up to 6 does, stop and report to the user (the ballast is not a browser; the user's sessions become the only measure).

- [ ] **Step 6: Shared or copied guest memory**

Run: `grep 'Memory: Mac free' out/perf/mem0-off-1.log | tail -1`
Rule: if `shared` is at least 90% of `guest view`, the host's view shares the game's pages: `footprint` counts `__GUESTRSV` twice and there is no second copy. If not, the host holds a copy, and removing it is the first cut of Milestone 2.

- [ ] **Step 7: FINDINGS**

Add to `docs/FINDINGS.md` a section `## 2026-12-08: memory accounting on the 16 GB M5 (Milestone 0)` with:
- the four (or more) passes' table from Step 4;
- the reference ballast and why;
- the shared-or-copy reading with the numbers;
- the largest owners at the peak (game, host: images, buffers, malloc, guest view).

If the reference ballast is not 3 GB, update the Goal line of `docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md` to that size.

```bash
git add docs/FINDINGS.md docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md
git commit -m "docs: M5 memory baseline with the ballast (Milestone 0)"
```

- [ ] **Step 8: Package mem0**

Game not running. Run: `bash scripts/macos/package_app.sh 0.5.17-mem0 2>&1 | tail -2`
Expected: `Built .../dist/Bloodborne.app (...) and .../dist/Bloodborne-macOS-0.5.17-mem0.zip`.

- [ ] **Step 9: The user's session**

Ask the user to play ~30 minutes with a browser and the Claude app open, started with `open -n --env BB_FRAME_STATS=1 dist/Bloodborne.app`. Then run `python3 tools/stall_report.py ~/Library/Logs/Bloodborne/game.log` (or the newest `ls -t ~/Library/Logs/Bloodborne/game-*.log`), add the result to the FINDINGS section, and commit:

```bash
git add docs/FINDINGS.md
git commit -m "docs: user session with the Memory line (0.5.17-mem0)"
```

---

## Milestone 1: image cap and memory-pressure reaction

### Task 6: the marks as pure functions, the image cap, BB_IMAGE_BUDGET_MB

**Files:**
- Create: `gpu/shim/bbport_image_budget.h`
- Create: `tests/test_image_budget.cpp`
- Modify: `gpu/shadps4/video_core/texture_cache/texture_cache.cpp` (`GarbageCollectImages`, ~lines 1131-1186; includes)
- Modify: `build_macos.sh` (`--test`, after `out/mac-settings-test`, ~line 122)

**Interfaces:**
- Produces (namespace `BbImageBudget`, header-only, constexpr):
  - `MiB`, `GiB`, `NoCap` (`~0ULL`);
  - `std::uint64_t DefaultCap(std::uint64_t physical)` (0 until Task 8);
  - `struct Inputs { working_set, charged, physical, cap_override, collect_pct = 70, pressure_pct = 80, critical_pct = 88; }` (all `std::uint64_t`);
  - `struct Marks { base, cap, collect, pressure, critical; }`;
  - `Marks Compute(const Inputs&)`;
  - `Marks Squeeze(const Marks&, std::uint64_t used, int level)`.
- Produces: `BB_IMAGE_BUDGET_MB=<MB>` sets the cap on any Mac (at least 256), `=0` no cap; the "Texture budget:" line gains `; image cap N MiB (BB_IMAGE_BUDGET_MB|physical memory)` or `; no image cap`.

- [ ] **Step 1: Write the failing test**

Create `tests/test_image_budget.cpp`:

```cpp
// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
// SPDX-License-Identifier: GPL-2.0-or-later
// gpu/shim/bbport_image_budget.h (build_macos.sh --test).
#include <cstdio>

#include "bbport_image_budget.h"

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

    if (failures) {
        std::fprintf(stderr, "%d image budget checks failed\n", failures);
        return 1;
    }
    std::printf("image budget tests passed\n");
    return 0;
}
```

- [ ] **Step 2: Run it to verify it fails**

Run: `cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port && /usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test`
Expected: FAIL: `'bbport_image_budget.h' file not found`.

- [ ] **Step 3: Write the header**

Create `gpu/shim/bbport_image_budget.h`:

```cpp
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
```

- [ ] **Step 4: Run the test**

Run: `/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test && out/image-budget-test`
Expected: `image budget tests passed`.

- [ ] **Step 5: Use it in the collector**

In `texture_cache.cpp`, add with the other includes (after `#include "bbport_toggles.h"`):

```cpp
#include <sys/sysctl.h>
#include "bbport_image_budget.h"
```

In `GarbageCollectImages`, replace the lines from `static bool marks_logged = false;` through the end of the `if (!marks_logged && layout != 0) { ... }` block with the code below (everything above them, including `charged`, stays; the replacement repeats the three `static const u64 trig_pct / pres_pct / crit_pct` lambdas unchanged):

```cpp
            static bool marks_logged = false;
            static const u64 trig_pct = [is_low_vram] {
                const char* e = std::getenv("BB_GC_TRIGGER");
                return e ? std::strtoull(e, nullptr, 10) : (is_low_vram ? 70 : 70);
            }();
            static const u64 pres_pct = [is_low_vram] {
                const char* e = std::getenv("BB_GC_PRESSURE");
                return e ? std::strtoull(e, nullptr, 10) : (is_low_vram ? 90 : 80);
            }();
            static const u64 crit_pct = [is_low_vram] {
                const char* e = std::getenv("BB_GC_CRITICAL");
                return e ? std::strtoull(e, nullptr, 10) : (is_low_vram ? 95 : 88);
            }();
            // bbport: at most an image cap from the Mac's physical memory (bbport_image_budget.h;
            // BB_IMAGE_BUDGET_MB=<MB> sets it on any Mac, at least 256; 0: no cap).
            static const u64 physical = [] {
                u64 bytes = 0;
                size_t size = sizeof bytes;
                return sysctlbyname("hw.memsize", &bytes, &size, nullptr, 0) == 0 ? bytes : u64{0};
            }();
            static const u64 cap_override = [] {
                const char* e = std::getenv("BB_IMAGE_BUDGET_MB");
                char* end = nullptr;
                const u64 mb = e ? std::strtoull(e, &end, 10) : 0;
                if (e == nullptr || end == e || *end != '\0') {
                    return u64{0};
                }
                return mb == 0 ? BbImageBudget::NoCap : std::max<u64>(mb, 256) << 20;
            }();
            BbImageBudget::Inputs inputs;
            inputs.working_set = base_mem;
            inputs.charged = charged;
            inputs.physical = physical;
            inputs.cap_override = cap_override;
            inputs.collect_pct = trig_pct;
            inputs.pressure_pct = pres_pct;
            inputs.critical_pct = crit_pct;
            const BbImageBudget::Marks marks = BbImageBudget::Compute(inputs);
            trigger_gc_memory = marks.collect;
            pressure_gc_memory = marks.pressure;
            critical_gc_memory = marks.critical;
            if (!marks_logged && layout != 0) {
                marks_logged = true;
                // bbport: with the budget, so a player's log tells where eviction starts on
                // that Mac (Supermedo/bloodborne_pc 4009083 logs its marks the same way).
                char cap_text[96];
                if (marks.cap == 0) {
                    std::snprintf(cap_text, sizeof cap_text, "no image cap");
                } else {
                    std::snprintf(cap_text, sizeof cap_text, "image cap %.0f MiB (%s)",
                                  marks.cap / 1048576.0,
                                  cap_override != 0 ? "BB_IMAGE_BUDGET_MB" : "physical memory");
                }
                std::printf("Texture budget: %.0f MiB, resident buffers charged as %.0f MiB "
                            "(%.0f resident, %s); %s; marks %.0f / %.0f / %.0f MiB "
                            "(collect / pressure / critical)\n",
                            budget / 1048576.0, charged / 1048576.0, resident / 1048576.0,
                            live_reference ? "BB_GC_RESIDENT_REF=live"
                                           : "the guest memory buffers as the previous layout",
                            cap_text, trigger_gc_memory / 1048576.0, pressure_gc_memory / 1048576.0,
                            critical_gc_memory / 1048576.0);
            }
```

This also removes the line `base_mem = base_mem > charged + (2ULL << 30) ? base_mem - charged : 2ULL << 30;` and the three `trigger_gc_memory = base_mem / 100 * ...` lines: `Compute` does both. `base_mem` may become `const u64`; leave it as is if the compiler does not warn.

- [ ] **Step 6: Run the test from build_macos.sh, build**

In `build_macos.sh`, after the line `out/mac-settings-test`, add:

```bash
    # The texture collector's marks and image cap (gpu/shim/bbport_image_budget.h).
    /usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test
    out/image-budget-test
```

Game not running. Run: `bash build_macos.sh 2>&1 | tail -2`
Expected: the arm64 host builds without errors.

- [ ] **Step 7: Smoke pass with a cap**

Run:
```bash
BB_GAME_DIR=<game folder> tools/m5_pass.sh mem-cap-smoke stand BB_IMAGE_BUDGET_MB=2560 > /dev/null 2>&1; echo "exit $?"
grep 'Texture budget:' out/perf/mem-cap-smoke.log
```
Expected: `exit 0`; `...; image cap 2560 MiB (BB_IMAGE_BUDGET_MB); marks 1792 / 2048 / 2253 MiB (collect / pressure / critical)`.

- [ ] **Step 8: Commit**

```bash
git add gpu/shim/bbport_image_budget.h tests/test_image_budget.cpp gpu/shadps4/video_core/texture_cache/texture_cache.cpp build_macos.sh
git commit -m "perf: texture marks as pure functions, image cap (BB_IMAGE_BUDGET_MB)"
```

### Task 7: the memory-pressure reaction

**Files:**
- Create: `gpu/shim/bbport_memory_pressure.h`
- Create: `gpu/shim/bbport_memory_pressure.cpp` (picked up by the `shim/*.cpp` glob in `gpu/CMakeLists.txt`)
- Modify: `tests/test_image_budget.cpp`
- Modify: `gpu/shadps4/video_core/texture_cache/texture_cache.h` (members, ~line 411)
- Modify: `gpu/shadps4/video_core/texture_cache/texture_cache.cpp` (constructor end ~line 61; `GarbageCollectImages`)

**Interfaces:**
- Consumes: `BbImageBudget::Squeeze`, `Marks` (Task 6); `BbSplit::Host()`.
- Produces (namespace `BbMemoryPressure`): `constexpr bool kDefaultOn = false;`, `constexpr int LevelFromFlags(unsigned long flags)`, `int StartLevel(const char* env, bool default_on = kDefaultOn)` (-1 off, else 0-2), `void Start()`, `int Level()`.
- Log lines: `Memory pressure reaction: on|off...` once at start; `Memory pressure <normal|warning|critical>: collector usage N MiB, collect mark N MiB (computed N)` per level change; `Memory pressure: N images evicted, collector usage A -> B MiB` once after the first collection under a new level.

- [ ] **Step 1: Write the failing tests**

In `tests/test_image_budget.cpp`, add `#include "bbport_memory_pressure.h"` after `#include "bbport_image_budget.h"`, and before `if (failures) {` add:

```cpp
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
```

Run: `/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test`
Expected: FAIL: `'bbport_memory_pressure.h' file not found`.

- [ ] **Step 2: Write the module**

Create `gpu/shim/bbport_memory_pressure.h`:

```cpp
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
```

Create `gpu/shim/bbport_memory_pressure.cpp`:

```cpp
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
```

Run: `/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test && out/image-budget-test`
Expected: `image budget tests passed`.

- [ ] **Step 3: Apply the level in the collector**

In `texture_cache.h`, after `u64 critical_gc_memory = 0;`, add:

```cpp
    int pressure_level = 0;       ///< bbport: the memory pressure level the marks follow
    bool pressure_report = false; ///< bbport: report what the first collection under it freed
    u64 pressure_used = 0;        ///< bbport: collector usage when that level arrived
    u64 pressure_freed_from = 0;  ///< bbport: BbStats::gc_freed_images then
```

In `texture_cache.cpp`, add `#include "bbport_memory_pressure.h"` and `#include "bbport_split.h"` next to `#include "bbport_image_budget.h"`. At the end of the `TextureCache::TextureCache(...)` constructor body, after the `if (base_mem > 0) { ... } else { ... }` block, add:

```cpp
    // bbport: the GPU host lowers the texture marks under the system's memory pressure
    // (bbport_memory_pressure.h; BB_MEMORY_PRESSURE).
    if (BbSplit::Host()) {
        BbMemoryPressure::Start();
    }
```

In `GarbageCollectImages`, right after `critical_gc_memory = marks.critical;` (Task 6), add:

```cpp
            // bbport: the system's memory pressure lowers the marks until it ends.
            const int level = BbMemoryPressure::Level();
            if (level != pressure_level) {
                static constexpr const char* level_names[] = {"normal", "warning", "critical"};
                const BbImageBudget::Marks next =
                    BbImageBudget::Squeeze(marks, total_used_memory, level);
                std::printf("Memory pressure %s: collector usage %.0f MiB, collect mark %.0f MiB "
                            "(computed %.0f)\n",
                            level_names[level], total_used_memory / 1048576.0,
                            next.collect / 1048576.0, marks.collect / 1048576.0);
                pressure_level = level;
                pressure_used = total_used_memory;
                pressure_report = level != 0 && total_used_memory >= next.collect;
                pressure_freed_from = BbStats::gc_freed_images.load(std::memory_order_relaxed);
            }
            const BbImageBudget::Marks applied =
                BbImageBudget::Squeeze(marks, pressure_used, pressure_level);
            trigger_gc_memory = applied.collect;
            pressure_gc_memory = applied.pressure;
            critical_gc_memory = applied.critical;
```

Then, after the aggressive pass (the `if (total_used_memory >= critical_gc_memory) { configure(true); ... }` block) and before the comment `// bbport: evictions under memory pressure, at most every 5 s`, add:

```cpp
    // bbport: what the first collection under a new memory pressure level freed (once per level).
    if (pressure_report) {
        pressure_report = false;
        std::printf("Memory pressure: %llu images evicted, collector usage %.0f -> %.0f MiB\n",
                    (unsigned long long)(BbStats::gc_freed_images.load(std::memory_order_relaxed) -
                                         pressure_freed_from),
                    pressure_used / 1048576.0, total_used_memory / 1048576.0);
    }
```

- [ ] **Step 4: Build and smoke-test with a forced level**

Game not running. Run: `bash build_macos.sh 2>&1 | tail -2` (no errors), then:
```bash
BB_GAME_DIR=<game folder> tools/m5_pass.sh mem-press-smoke stand BB_IMAGE_BUDGET_MB=2560 BB_MEMORY_PRESSURE=warn > /dev/null 2>&1; echo "exit $?"
grep -E 'Memory pressure|Texture budget' out/perf/mem-press-smoke.log | head -5
BB_GAME_DIR=<game folder> tools/m5_pass.sh mem-press-off stand > /dev/null 2>&1; grep 'Memory pressure reaction' out/perf/mem-press-off.log
```
Expected: `exit 0`; `Memory pressure reaction: on (starting at warning)`; a `Memory pressure warning: collector usage N MiB, collect mark M MiB (computed 1792)` line with M = max(75% of N, 1280) when that is below 1792; if usage reached the squeezed mark, one `Memory pressure: K images evicted, ...` line. The second pass prints `Memory pressure reaction: off`.

- [ ] **Step 5: Commit**

```bash
git add gpu/shim/bbport_memory_pressure.h gpu/shim/bbport_memory_pressure.cpp tests/test_image_budget.cpp gpu/shadps4/video_core/texture_cache/texture_cache.h gpu/shadps4/video_core/texture_cache/texture_cache.cpp
git commit -m "perf: texture marks follow the system's memory pressure (BB_MEMORY_PRESSURE, off)"
```

### Task 8: A/B with the ballast, then the defaults (controller runs the passes)

B = the reference ballast from Task 5. The Mac as in Task 5 Step 2. Each script is scratch (`out/perf/`, not committed), run in the background with `BB_GAME_DIR=<game folder> bash out/perf/<script>.sh`.

**Decision rule** (for every round): a candidate wins if **both** of its passes, each compared with the mean of its two neighbouring reference passes, have an FPS median at least 1.0 higher **or** at least 3 fewer windows under 57, and neither is worse on the other measure (FPS median −0.5 or windows under 57 +2 at most). A cap candidate is also rejected when more than a quarter of its Memory lines show write-backs:
```bash
echo "$(grep -c 'written back [1-9]' out/perf/X.log) of $(grep -c 'Memory: Mac free' out/perf/X.log)"
```
Among winners, the highest mean FPS median wins; on a tie, the larger cap (less churn).

- [ ] **Step 1: Round 1: caps**

`out/perf/mem1-caps.sh`:

```bash
#!/bin/bash
# Milestone 1, round 1: image caps with the reference ballast (plan 2026-12-08-m5-memory-footprint, Task 8).
set -u
cd "$(dirname "$0")/../.."
B=${B:?reference ballast GB}
run() { BALLAST_GB=$B tools/m5_pass.sh "$@" > "out/perf/$1.report" 2>&1; sleep 90; }
run mem1-ref-1 route
run mem1-cap2048-1 route BB_IMAGE_BUDGET_MB=2048
run mem1-cap2560-1 route BB_IMAGE_BUDGET_MB=2560
run mem1-ref-2 route
run mem1-cap3072-1 route BB_IMAGE_BUDGET_MB=3072
run mem1-cap2048-2 route BB_IMAGE_BUDGET_MB=2048
run mem1-ref-3 route
run mem1-cap2560-2 route BB_IMAGE_BUDGET_MB=2560
run mem1-cap3072-2 route BB_IMAGE_BUDGET_MB=3072
run mem1-ref-4 route
```

Run: `B=<B> BB_GAME_DIR=<game folder> bash out/perf/mem1-caps.sh` (background, ~55 minutes). Neighbours: cap2048-1 → ref-1/ref-2; cap2560-1 → ref-1/ref-2; cap3072-1 and cap2048-2 → ref-2/ref-3; cap2560-2 and cap3072-2 → ref-3/ref-4. Apply the rule; C = the winning cap in MiB, or none.

- [ ] **Step 2: Round 2: the pressure reaction**

`out/perf/mem1-press.sh` (CAP = `BB_IMAGE_BUDGET_MB=<C>` or, with no winning cap, `BB_IMAGE_BUDGET_MB=0`):

```bash
#!/bin/bash
# Milestone 1, round 2: the memory-pressure reaction on top of the chosen cap (Task 8).
set -u
cd "$(dirname "$0")/../.."
B=${B:?reference ballast GB}
CAP=${CAP:?BB_IMAGE_BUDGET_MB=...}
run() { BALLAST_GB=$B tools/m5_pass.sh "$@" > "out/perf/$1.report" 2>&1; sleep 90; }
run mem1-pref-1 route "$CAP"
run mem1-press-1 route "$CAP" BB_MEMORY_PRESSURE=1
run mem1-pref-2 route "$CAP"
run mem1-press-2 route "$CAP" BB_MEMORY_PRESSURE=1
run mem1-pref-3 route "$CAP"
```

Run: `B=<B> CAP=BB_IMAGE_BUDGET_MB=<C or 0> BB_GAME_DIR=<game folder> bash out/perf/mem1-press.sh`. Count the pressure events: `grep -c 'Memory pressure \(warning\|critical\)' out/perf/mem1-press-*.log`. If no pass saw an event, the reaction is untested by the route: record that and keep it off.

- [ ] **Step 3: Round 3: no worse without the ballast**

With W = the winning switches (cap and/or `BB_MEMORY_PRESSURE=1`; skip this round if nothing won):

```bash
#!/bin/bash
# Milestone 1, round 3: the winners without the ballast must not be worse (Task 8).
set -u
cd "$(dirname "$0")/../.."
read -r -a W <<< "${W:?winning VAR=value switches}"
run() { BALLAST_GB=0 tools/m5_pass.sh "$@" > "out/perf/$1.report" 2>&1; sleep 90; }
run mem1-nref-1 route
run mem1-nwin-1 route "${W[@]}"
run mem1-nwin-2 route "${W[@]}"
run mem1-nref-2 route
```

Saved as `out/perf/mem1-noballast.sh`, run with `W="BB_IMAGE_BUDGET_MB=<C> BB_MEMORY_PRESSURE=1" BB_GAME_DIR=<game folder> bash out/perf/mem1-noballast.sh`. The winners stay only if neither `nwin` pass has an FPS median more than 0.5 below the refs' mean or more than 2 extra windows under 57.

- [ ] **Step 4: Set the defaults (implementer subagent or controller)**

If a cap won and survived round 3, replace `DefaultCap` in `gpu/shim/bbport_image_budget.h` with (C = the winning MiB value, written as a literal):

```cpp
/// The image cap on 16 GB Macs (A/B with the memory ballast, FINDINGS 2026-12-08 Milestone 1).
constexpr std::uint64_t kCap16GB = C * MiB;

/// The image cap on a Mac with `physical` bytes of memory, 0 = none: Macs with 24 GB or less get
/// kCap16GB in proportion to their memory, at least 1 GiB.
constexpr std::uint64_t DefaultCap(std::uint64_t physical) {
    if (physical == 0 || physical > 24 * GiB) {
        return 0;
    }
    return std::max(physical / MiB * (kCap16GB / MiB) / 16384 * MiB, GiB);
}
```

and in `tests/test_image_budget.cpp`: change the two uncapped expectations to `Compute(Mac16(NoCap))` (the first `Marks m = Compute(Mac16());` and `const Marks base = Compute(Mac16());`), and replace the "No default cap yet" loop with:

```cpp
    // The default cap: in proportion to 16 GB's on Macs with 24 GB or less, at least 1 GiB.
    CHECK(DefaultCap(16 * GiB) == kCap16GB);
    CHECK(DefaultCap(8 * GiB) == std::max(kCap16GB / 2, GiB));
    CHECK(DefaultCap(24 * GiB) == kCap16GB / 2 * 3);
    CHECK(DefaultCap(32 * GiB) == 0 && DefaultCap(48 * GiB) == 0 && DefaultCap(0) == 0);
    m = Compute(Mac16());
    CHECK(m.base == kCap16GB && m.cap == kCap16GB);
```

If the reaction won, set `constexpr bool kDefaultOn = true;` in `bbport_memory_pressure.h` (its comment: `/// On by default since the A/B (FINDINGS 2026-12-08 Milestone 1); BB_MEMORY_PRESSURE=0 turns it off.`).

Run: `/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test && out/image-budget-test` → `image budget tests passed`; then (game not running) `bash build_macos.sh --test 2>&1 | tail -3` → no failures.

- [ ] **Step 5: Confirm the defaults**

Two route passes with the reference ballast and no switches, each after a reference with the old behaviour forced (`BB_IMAGE_BUDGET_MB=0 BB_MEMORY_PRESSURE=0`):

```bash
#!/bin/bash
# Milestone 1: the new defaults against the old behaviour, with the ballast (Task 8 Step 5).
set -u
cd "$(dirname "$0")/../.."
B=${B:?reference ballast GB}
run() { BALLAST_GB=$B tools/m5_pass.sh "$@" > "out/perf/$1.report" 2>&1; sleep 90; }
run mem1-old-1 route BB_IMAGE_BUDGET_MB=0 BB_MEMORY_PRESSURE=0
run mem1-def-1 route
run mem1-old-2 route BB_IMAGE_BUDGET_MB=0 BB_MEMORY_PRESSURE=0
run mem1-def-2 route
```

Check `grep -E 'Texture budget|Memory pressure reaction' out/perf/mem1-def-1.log` shows `image cap C MiB (physical memory)` and the reaction's state as set. Goal check: both `def` passes FPS median ≥ 58 and ≤ 5 windows under 57.

- [ ] **Step 6: FINDINGS and commit**

Add `## 2026-12-08: image cap and memory-pressure reaction (Milestone 1)` to `docs/FINDINGS.md`: every pass's FPS median, windows under 57, spikes, images peak, evicted and written back, pressure events; the winners; the defaults; the goal check.

```bash
git add docs/FINDINGS.md gpu/shim/bbport_image_budget.h gpu/shim/bbport_memory_pressure.h tests/test_image_budget.cpp
git commit -m "perf: image cap and memory-pressure defaults from the M5 A/B"
```

(If nothing won, commit only FINDINGS: `docs: M5 image cap and memory-pressure A/B (no default change)`.)

### Task 9: package mem1, the user's session, what next (controller)

- [ ] **Step 1: Package**

Game not running. Run: `bash scripts/macos/package_app.sh 0.5.17-mem1 2>&1 | tail -2`
Expected: `Built .../dist/Bloodborne-macOS-0.5.17-mem1.zip`.

- [ ] **Step 2: The user's session**

Ask the user to play ~30 minutes with a browser and the Claude app open: `open -n --env BB_FRAME_STATS=1 dist/Bloodborne.app`. Read it: `python3 tools/stall_report.py ~/Library/Logs/Bloodborne/game.log`, and `grep -E 'Memory pressure|Texture budget' ~/Library/Logs/Bloodborne/game.log | head`.

- [ ] **Step 3: FINDINGS, the goal, the next plan**

Add the session to the Milestone 1 FINDINGS section and commit (`docs: user session with 0.5.17-mem1`).

- Goal met (route with the ballast in Task 8 Step 5, and the session: median ≥ 58, ≤ 5 windows under 57): stop; tell the user; Milestones 2-3 are not needed.
- Not met: tell the user, and propose writing the Milestone 2 plan (GPU host leftovers: Malloc Large, IOAccelerator, and the guest copy if Task 5 found one), ordered by the largest owners in the Memory lines of Task 8's passes.
