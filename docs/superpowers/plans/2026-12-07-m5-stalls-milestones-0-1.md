# M5 Stalls, Milestones 0-1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Measure exactly why a base M5 MacBook Air drops to 40-50 FPS at 1080p MetalFX Performance, then apply and A/B the cheap fixes (fault-path priority and spin, thread QoS, drawables).

**Architecture:** A Python stall report classifies the game log's spike lines by cause. The shared control block (`host/bbgpu_shared.h`) gains a fault record timestamp, host-side fault breakdown counters, a spin-then-wait helper and an environment-driven QoS helper. The spike line prints the breakdown. A pass script runs the scripted city route or the save-copy stand on a scratch data folder. Each fix sits behind an environment variable and becomes the default only if it wins on the user's Mac.

**Tech Stack:** C11 (bb-probe x86-64 under Rosetta, bbgpu-host arm64), C++20 (GPU library), Python 3 (report and its unittest), bash. Build and tests: `bash build_macos.sh` and `bash build_macos.sh --test`.

Spec: `docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md`. Milestones 2-4 (F2-F4, area loads, GPU fixed cost) get their own plan once Task 9's numbers say which applies.

## Global Constraints

- Branch `perf-m5-stalls` (from `recommended-settings`). Nothing pushed or merged without the user asking.
- Every change behind an environment variable; on by default only if the stall report or GPU ms improves on the user's Mac with the same scene, and screenshots at the same spots do not change.
- Profile for every measurement: 1920 × 1080, MetalFX Performance (`preset=3`), 60 FPS cap (route) or uncapped (stand).
- Results go to `docs/FINDINGS.md` (English); code, commits and docs in English.
- Test runs only with a scratch `BB_DATA_DIR` (`out/perf/...`), never `~/Library/Application Support/Bloodborne`.
- Never attach lldb or debugserver to the Rosetta (x86-64) process; never send signals to guest threads.
- No builds or `package_app.sh` while the game runs from the checkout or `dist/`.
- Game folder for runs: `BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173'` (passed on the command line, never written into a committed file).
- The Mac must be free (no other apps working) during scripted passes; 90 s cool-down between passes.
- Shared block version goes 13 → 14 in Task 2 (both processes are built from the same header).

---

## File Structure

- Create `tools/stall_report.py`: parses a game log (raw run.sh output or the launcher's session log), classifies spike lines, prints counts per cause, Frame stats FPS distribution and the fault-wait split.
- Create `tests/test_stall_report.py`: unittest with recorded lines.
- Create `tools/m5_pass.sh`: one measured pass (route or stand) on a scratch data folder, then the stall report.
- Create `tests/test_fault_wait.c`: spin-then-wait, QoS parsing, environment microseconds, fault record layout (both architectures).
- Modify `host/bbgpu_shared.h`: `bbgpu_wait_word_spin`, `bbgpu_reply_wait_spin`, `bbgpu_qos_parse`, `bbgpu_qos_apply_env`, `bbgpu_env_us_ns`; `BbGpuFault.pushed_ns`; `fault_pickup_ns`, `fault_work_ns`, `fault_protect_ns`; version 14.
- Modify `gpu/shim/bbport_split.cpp`: fault push time, F1 spin on the reply, F1 QoS on `bb:GpuProtect`.
- Modify `host/main.c`: fault thread breakdown and F1 QoS.
- Modify `host/host_runtime.c`: protect relay time per thread, F1 spin on the acknowledgement.
- Modify `gpu/shadps4/core/libraries/videoout/driver.cpp`: breakdown in the spike line.
- Modify `gpu/shadps4/video_core/renderer_vulkan/vk_draw_prep.cpp`, `vk_draw_pipe.h`, `host/main.c` (ring thread): `BB_PREP_QOS`, `BB_RENDER_QOS`.
- Modify `src/runtime_thread.c`, `tests/test_runtime.c`: `BB_GAME_QOS`.
- Modify `build_macos.sh`: the two new tests in `--test`.
- Modify `docs/FINDINGS.md`: baseline and each A/B.

---

### Task 1: Stall report

**Files:**
- Create: `tools/stall_report.py`
- Create: `tests/test_stall_report.py`
- Modify: `build_macos.sh` (the `for suite in ...` loop of `--test`)

**Interfaces:**
- Produces: `tools/stall_report.py <log>` prints a text report. Python functions `parse_spike(line) -> dict | None`, `classify(spike: dict) -> str`, `report(lines: list[str]) -> str`; `CAUSES` tuple. Spike dict keys: `game`, `acquire`, `ahead`, `host_copies`, `compile_wait`, `faults`, `fault_wait`, `main_cpu`, `busiest_ms`, `cause`, and `pickup`, `work`, `protect` only when the line has the Task 4 breakdown.

- [ ] **Step 1: Write the failing test**

Create `tests/test_stall_report.py`:

```python
"""tools/stall_report.py: spike classification and the report (run: PYTHONPATH=tests python3 -m unittest test_stall_report)."""
import importlib.util
import unittest

from paths import ROOT

_spec = importlib.util.spec_from_file_location('stall_report', ROOT / 'tools' / 'stall_report.py')
stall_report = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(stall_report)

FAULT = ("Spike #2246 (1 frames after #2245), ms apart: game 26.0!, flip 16.6, present 16.7, display 0.0 | "
         "game->host 0.07, host->flip packet 0.7, frame prep 5.1, queued 0.0, flip->presented 32.6 (acquire 16.7, "
         "submit 0.0, vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 0.8 ms, 0 preempted, 77 draws; "
         "recording busy 20.9 idle 10.4, frames-ahead wait 0.0, recorder waits 15.4, host copies 0.3; 1 GPU frames "
         "done; 0 compiles (0.0 ms waited) | game: 9 GPU page faults, 20.0 ms waited; on CPU: main thread 5.5 ms, "
         "flip thread 0.7 ms, all threads 3.7 ms, busiest GXRenderThread 0.7 ms")
MAIN = ("Spike #3 (1 frames after #2), ms apart: game 53.7!, flip 49.3!, present 38.5!, display 0.0 | game->host "
        "0.06, host->flip packet 1.7, frame prep 0.1, queued 0.0, flip->presented 0.3 (acquire 0.1, submit 0.2, "
        "vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 1.5 ms, 0 preempted, 3 draws; recording "
        "busy 2.3 idle 47.0, frames-ahead wait 0.0, recorder waits 7.3, host copies 1.5; 1 GPU frames done; 0 "
        "compiles (0.0 ms waited) | game: 1 GPU page faults, 0.1 ms waited; on CPU: main thread 45.0 ms, flip "
        "thread 6.5 ms, all threads 10.9 ms, busiest GXRenderThread 6.4 ms")
DRAWABLE = ("Spike #4 (1 frames after #3), ms apart: game 16.0, flip 14.7, present 26.3!, display 0.0 | game->host "
            "0.11, host->flip packet 0.4, frame prep 0.1, queued 0.0, flip->presented 11.8 (acquire 11.7, submit 0.1, "
            "vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 0.4 ms, 0 preempted, 3 draws; recording "
            "busy 0.5 idle 14.2, frames-ahead wait 0.0, recorder waits 1.1, host copies 0.2; 1 GPU frames done; 0 "
            "compiles (0.0 ms waited) | game: 1 GPU page faults, 0.1 ms waited; on CPU: main thread 13.6 ms, flip "
            "thread 0.6 ms, all threads 2.7 ms, busiest GXRenderThread 0.7 ms")
OTHER_THREAD = ("Spike #2264 (1 frames after #2263), ms apart: game 25.2!, flip 29.1!, present 29.1!, display 0.0 | "
                "game->host 0.08, host->flip packet 5.4, frame prep 0.1, queued 0.0, flip->presented 0.2 (acquire 0.0, "
                "submit 0.1, vkQueuePresent 0.0), presented->display 0.0 | GPU thread on CPU 1.2 ms, 0 preempted, 96 "
                "draws; recording busy 7.0 idle 22.0, frames-ahead wait 0.0, recorder waits 6.0, host copies 0.4; 1 GPU "
                "frames done; 0 compiles (0.0 ms waited) | game: 6 GPU page faults, 2.2 ms waited; on CPU: main thread "
                "16.0 ms, flip thread 1.2 ms, all threads 70.4 ms, busiest Core.Res.PostProcessor_0 23.5 ms")
SPLIT = FAULT.replace("20.0 ms waited;", "20.0 ms waited (host pickup 1.0, locks+work 12.0, protect relay 5.0);")
WINDOW = ("Frame stats: 60.0 FPS, worst frame 20.3 ms (vblank 60 Hz); 0 shader/pipeline compiles, 0.0 ms; 0 recorder "
          "syncs; 30 write faults/s, 0 hot pages; GPU thread 26.54 us/draw, 7 draws/frame, idle 97.9%")
PREFIX = "2026-12-07T20:32:41.454-03:00 INFO   "


class StallReportTest(unittest.TestCase):
    def test_parse_fields(self):
        s = stall_report.parse_spike(FAULT)
        self.assertEqual(s['game'], 26.0)
        self.assertEqual(s['acquire'], 16.7)
        self.assertEqual(s['faults'], 9)
        self.assertEqual(s['fault_wait'], 20.0)
        self.assertEqual(s['main_cpu'], 5.5)
        self.assertEqual(s['busiest_ms'], 0.7)
        self.assertNotIn('pickup', s)

    def test_not_a_spike(self):
        self.assertIsNone(stall_report.parse_spike(WINDOW))

    def test_causes(self):
        self.assertEqual(stall_report.parse_spike(FAULT)['cause'], 'fault')
        self.assertEqual(stall_report.parse_spike(MAIN)['cause'], 'main_thread')
        self.assertEqual(stall_report.parse_spike(DRAWABLE)['cause'], 'drawable')
        self.assertEqual(stall_report.parse_spike(OTHER_THREAD)['cause'], 'other_thread')

    def test_session_log_prefix(self):
        self.assertEqual(stall_report.parse_spike(PREFIX + MAIN)['cause'], 'main_thread')

    def test_split(self):
        s = stall_report.parse_spike(SPLIT)
        self.assertEqual((s['pickup'], s['work'], s['protect']), (1.0, 12.0, 5.0))
        text = stall_report.report([SPLIT])
        self.assertIn('host pickup 1.0 ms, locks+work 12.0 ms, protect relay 5.0 ms, reply and game side 2.0 ms', text)

    def test_report(self):
        text = stall_report.report([PREFIX + WINDOW, FAULT, MAIN, DRAWABLE, OTHER_THREAD,
                                    WINDOW.replace('60.0 FPS', '48.5 FPS')])
        self.assertIn('Frame stats windows: 2, FPS median 54.2, lowest 48.5, under 57: 1, under 50: 1', text)
        self.assertIn('Spikes printed: 4, over 50 ms: 1', text)
        self.assertRegex(text, r'fault\s+1\s+25%')
        self.assertRegex(text, r'main_thread\s+1\s+25%')
        self.assertIn('Fault wait in spikes: median 1.2 ms', text)


if __name__ == '__main__':
    unittest.main()
```

- [ ] **Step 2: Run it to see it fail**

Run: `PYTHONPATH=tests python3 -m unittest test_stall_report`
Expected: error, `FileNotFoundError` (or `No such file`) for `tools/stall_report.py`.

- [ ] **Step 3: Write the report**

Create `tools/stall_report.py`:

```python
#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2026 Mark Hall
# SPDX-License-Identifier: GPL-2.0-or-later
"""Why frames were slow: a game log with BB_FRAME_STATS=1 -> causes and Frame stats FPS.

usage: tools/stall_report.py <game log>

Works on run.sh output and on the launcher's session logs (~/Library/Logs/Bloodborne/game.log).
Each printed "Spike #" line (at most 20 per 5 s Frame stats window) gets one cause, checked in
this order: fault (the game waited > 3 ms on GPU page faults), compile (> 3 ms on shader
compiles), area_load (> 5 ms on host copies), gpu_ahead (> 5 ms frames-ahead wait), drawable
(> 8 ms acquiring a drawable), main_thread (the game's main thread on CPU for > 80% of the game
interval), other_thread (the busiest game thread > 80%), else other.
docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md
"""
import re
import statistics
import sys

CAUSES = ('fault', 'compile', 'area_load', 'gpu_ahead', 'drawable', 'main_thread', 'other_thread', 'other')

_NUM = r'([\d.]+)'
_FIELDS = {
    'game': r'ms apart: game ' + _NUM,
    'acquire': r'\(acquire ' + _NUM,
    'ahead': r'frames-ahead wait ' + _NUM,
    'host_copies': r'host copies ' + _NUM,
    'compile_wait': r'compiles \(' + _NUM + r' ms waited\)',
    'faults': r'game: (\d+) GPU page faults',
    'fault_wait': r'GPU page faults, ' + _NUM + r' ms waited',
    'pickup': r'host pickup ' + _NUM,
    'work': r'locks\+work ' + _NUM,
    'protect': r'protect relay ' + _NUM,
    'main_cpu': r'main thread ' + _NUM + r' ms',
    'busiest_ms': r'busiest .+ ' + _NUM + r' ms\s*$',
}
_OPTIONAL = ('pickup', 'work', 'protect')


def classify(s):
    game = s['game'] or 1e-9
    if s['fault_wait'] > 3:
        return 'fault'
    if s['compile_wait'] > 3:
        return 'compile'
    if s['host_copies'] > 5:
        return 'area_load'
    if s['ahead'] > 5:
        return 'gpu_ahead'
    if s['acquire'] > 8:
        return 'drawable'
    if s['main_cpu'] > 0.8 * game:
        return 'main_thread'
    if s['busiest_ms'] > 0.8 * game:
        return 'other_thread'
    return 'other'


def parse_spike(line):
    if not re.search(r'Spike #\d+', line):
        return None
    s = {}
    for key, pattern in _FIELDS.items():
        m = re.search(pattern, line)
        if m:
            s[key] = float(m.group(1))
        elif key not in _OPTIONAL:
            s[key] = 0.0
    s['cause'] = classify(s)
    return s


def report(lines):
    spikes, fps = [], []
    for line in lines:
        line = line.rstrip()
        s = parse_spike(line)
        if s:
            spikes.append(s)
            continue
        m = re.search(r'Frame stats: ' + _NUM + ' FPS', line)
        if m:
            fps.append(float(m.group(1)))
    out = []
    if fps:
        out.append(f'Frame stats windows: {len(fps)}, FPS median {statistics.median(fps):.1f}, '
                   f'lowest {min(fps):.1f}, under 57: {sum(f < 57 for f in fps)}, under 50: {sum(f < 50 for f in fps)}')
    if spikes:
        out.append(f'Spikes printed: {len(spikes)}, over 50 ms: {sum(s["game"] > 50 for s in spikes)}')
        out.append('cause         count  share  median game ms')
        for cause in CAUSES:
            group = [s for s in spikes if s['cause'] == cause]
            if group:
                median = statistics.median(s['game'] for s in group)
                out.append(f'{cause:<12} {len(group):6d} {100 * len(group) / len(spikes):5.0f}% {median:8.1f}')
        waits = [s['fault_wait'] for s in spikes if s['faults']]
        if waits:
            out.append(f'Fault wait in spikes: median {statistics.median(waits):.1f} ms, '
                       f'p90 {sorted(waits)[int(len(waits) * 0.9)]:.1f} ms')
        split = [s for s in spikes if 'pickup' in s]
        if split:
            total = {k: sum(s[k] for s in split) for k in ('fault_wait', 'pickup', 'work', 'protect')}
            rest = max(total['fault_wait'] - total['pickup'] - total['work'] - total['protect'], 0.0)
            out.append(f'Fault wait split: host pickup {total["pickup"]:.1f} ms, locks+work {total["work"]:.1f} ms, '
                       f'protect relay {total["protect"]:.1f} ms, reply and game side {rest:.1f} ms')
    return '\n'.join(out) if out else 'No Frame stats or spike lines (was BB_FRAME_STATS=1 set?)'


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2
    with open(argv[1], errors='replace') as f:
        print(report(f.readlines()))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
```

Then: `chmod +x tools/stall_report.py`.

- [ ] **Step 4: Run the test**

Run: `PYTHONPATH=tests python3 -m unittest test_stall_report`
Expected: `Ran 6 tests ... OK`. (Report numbers: FPS median of 60.0 and 48.5 is 54.2 after rounding 54.25; the four spikes' fault waits are 20.0, 0.1, 0.1, 2.2 → median 1.2 (1.15 rounded); only MAIN's game interval exceeds 50 ms.)

- [ ] **Step 5: Check it on the real play log**

Run: `python3 tools/stall_report.py out/macdata-calib/results/play.log`
Expected: `Frame stats windows: 140, ...` and a table whose `fault` row is the largest (about 1,094 of 1,661 spikes, matching the spec's table).

- [ ] **Step 6: Add the suite to `--test`**

In `build_macos.sh`, in the loop that starts `for suite in test_patches test_patch_guard test_code_patches`, add `test_stall_report` to the end of the list (after `test_mods`).

- [ ] **Step 7: Commit**

```bash
git add tools/stall_report.py tests/test_stall_report.py build_macos.sh
git commit -m "tools: stall report, the causes of slow frames from a BB_FRAME_STATS log"
```

---

### Task 2: Shared-block helpers and fault record time (version 14)

**Files:**
- Modify: `host/bbgpu_shared.h` (includes; version at line 37; `BbGpuFault` at ~line 152; end of `BbGpuShared` at ~line 243; after `bbgpu_wake_word` at ~line 299; `bbgpu_reply_wait` at ~line 420)
- Create: `tests/test_fault_wait.c`
- Modify: `build_macos.sh` (after the `bbgpu-rings-test` lines in `--test`)

**Interfaces:**
- Produces:
  - `static inline int bbgpu_wait_word_spin(uint32_t *word, uint32_t value, uint64_t timeout_ns, uint64_t spin_ns)`: as `bbgpu_wait_word`, spinning up to `spin_ns` first.
  - `static inline int bbgpu_reply_wait_spin(BbGpuShared *s, int slot, int64_t *result, uint64_t timeout_ns, uint64_t spin_ns)`; `bbgpu_reply_wait(s, slot, result, timeout_ns)` keeps its signature and calls it with `spin_ns = 0`.
  - `static inline qos_class_t bbgpu_qos_parse(const char *value, qos_class_t fallback)`: `"background"`, `"utility"`, `"initiated"`, `"interactive"`.
  - `static inline void bbgpu_qos_apply_env(const char *name, qos_class_t fallback)`: `QOS_CLASS_UNSPECIFIED` leaves the thread alone.
  - `static inline uint64_t bbgpu_env_us_ns(const char *name)`: microseconds from the environment as ns, 0 if unset or not positive.
  - `BbGpuFault.pushed_ns` (u64, `bbgpu_now_ns()` at the push).
  - `BbGpuShared.fault_pickup_ns`, `fault_work_ns`, `fault_protect_ns` (u64, host-written sums).

- [ ] **Step 1: Write the failing test**

Create `tests/test_fault_wait.c`:

```c
// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
/* Spin-then-wait, QoS and environment helpers of host/bbgpu_shared.h, and the fault record's push
 * time. Built for both architectures (build_macos.sh --test).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "host/bbgpu_shared.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

static uint32_t *word; /* in a shared mapping: the helpers wait with OS_SYNC_WAIT_ON_ADDRESS_SHARED */

static void *changer(void *unused) {
    (void)unused;
    const struct timespec t = {0, 2000000}; /* 2 ms */
    nanosleep(&t, NULL);
    __atomic_store_n(word, 1, __ATOMIC_RELEASE);
    bbgpu_wake_word(word);
    return NULL;
}

int main(void) {
    word = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    assert(word != MAP_FAILED);
    /* Changed already: 0 at once, with or without a spin. */
    *word = 5;
    assert(bbgpu_wait_word_spin(word, 4, 1000000, 0) == 0);
    assert(bbgpu_wait_word_spin(word, 4, 1000000, 50000) == 0);
    /* Unchanged: -1 once the spin (1 ms) and the timeout (3 ms) have passed. */
    *word = 0;
    const uint64_t t0 = bbgpu_now_ns();
    assert(bbgpu_wait_word_spin(word, 0, 3000000, 1000000) == -1);
    assert(bbgpu_now_ns() - t0 >= 3000000);
    /* Changed by another thread after the spin: woken, 0. */
    pthread_t thread;
    pthread_create(&thread, NULL, changer, NULL);
    assert(bbgpu_wait_word_spin(word, 0, UINT64_C(1000000000), 100000) == 0);
    pthread_join(thread, NULL);
    assert(*word == 1);
    /* QoS names. */
    assert(bbgpu_qos_parse(NULL, QOS_CLASS_BACKGROUND) == QOS_CLASS_BACKGROUND);
    assert(bbgpu_qos_parse("utility", QOS_CLASS_BACKGROUND) == QOS_CLASS_UTILITY);
    assert(bbgpu_qos_parse("initiated", QOS_CLASS_BACKGROUND) == QOS_CLASS_USER_INITIATED);
    assert(bbgpu_qos_parse("interactive", QOS_CLASS_UNSPECIFIED) == QOS_CLASS_USER_INTERACTIVE);
    assert(bbgpu_qos_parse("background", QOS_CLASS_UNSPECIFIED) == QOS_CLASS_BACKGROUND);
    assert(bbgpu_qos_parse("fast", QOS_CLASS_UTILITY) == QOS_CLASS_UTILITY);
    bbgpu_qos_apply_env("BB_TEST_QOS_UNSET", QOS_CLASS_UNSPECIFIED); /* leaves the thread alone */
    setenv("BB_TEST_QOS", "utility", 1);
    bbgpu_qos_apply_env("BB_TEST_QOS", QOS_CLASS_UNSPECIFIED);
    assert(qos_class_self() == QOS_CLASS_UTILITY);
    /* Microseconds from the environment. */
    setenv("BB_TEST_US", "25", 1);
    assert(bbgpu_env_us_ns("BB_TEST_US") == 25000);
    setenv("BB_TEST_US", "-3", 1);
    assert(bbgpu_env_us_ns("BB_TEST_US") == 0);
    unsetenv("BB_TEST_US");
    assert(bbgpu_env_us_ns("BB_TEST_US") == 0);
    /* The fault record carries its push time and stays 8-byte sized. */
    const BbGpuFault fault = {{BBGPU_REC_FAULT, sizeof(BbGpuFault)}, UINT64_C(0x7000001000), 3, 1, 123};
    assert(fault.pushed_ns == 123 && sizeof(BbGpuFault) % 8 == 0);
    puts("PASS: fault wait helpers");
    return 0;
}
```

- [ ] **Step 2: Run it to see it fail**

Run:
```bash
/usr/bin/clang -arch arm64 -std=c11 -O2 -Wall -Wextra -Werror -I. tests/test_fault_wait.c -o out/fault-wait-test
```
Expected: compile errors (`bbgpu_wait_word_spin` undeclared, `BbGpuFault` has no `pushed_ns`).

- [ ] **Step 3: Add the helpers and fields**

In `host/bbgpu_shared.h`:

1. With the other includes (after `#include <os/os_sync_wait_on_address.h>`), add:
```c
#include <pthread.h>
#include <pthread/qos.h>
#include <stdlib.h>
```

2. Version (replace the two-line `#define BBGPU_SHARED_VERSION 13u ...` comment block):
```c
#define BBGPU_SHARED_VERSION 14u /* 6: mouse look; 7: mouse wheel; 12: native Mac Settings snapshot;
                                   13: mouse motion totals (direct mouse camera); 14: fault breakdown */
```

3. `BbGpuFault` (replace its typedef line):
```c
typedef struct { BbGpuRecord r; uint64_t address; uint32_t slot, write; uint64_t pushed_ns; /* bbgpu_now_ns() at the push */ } BbGpuFault; /* seq: GpuIdle: SubmitDones handled */
```

4. At the end of `BbGpuShared`, after `int64_t mouse_x_q8, mouse_y_q8;`, before `} BbGpuShared;`:
```c
    /* Fault breakdown (host side; docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md):
     * summed over relayed faults, ns: push to pickup by the host's fault thread, the handler outside
     * the protect relay (cache locks and invalidation), the protect relay round trips to the game. */
    BBGPU_ALIGNAS(BBGPU_CACHE_LINE) uint64_t fault_pickup_ns, fault_work_ns, fault_protect_ns;
```

5. After `bbgpu_wake_word`:
```c
/* bbgpu_wait_word, spinning up to spin_ns first: for a blocked thread that expects a quick answer
 * (a fault's reply, a protect acknowledgement). Same results. */
static inline int bbgpu_wait_word_spin(uint32_t *word, uint32_t value, uint64_t timeout_ns, uint64_t spin_ns) {
    if (spin_ns) {
        const uint64_t until = bbgpu_now_ns() + spin_ns;
        do {
            for (int i = 0; i < 64; ++i) {
                if (__atomic_load_n(word, __ATOMIC_ACQUIRE) != value) return 0;
                bbgpu_cpu_relax();
            }
        } while (bbgpu_now_ns() < until);
    }
    return bbgpu_wait_word(word, value, timeout_ns);
}

/* QoS class named by an environment value: "background", "utility", "initiated" (user initiated),
 * "interactive" (user interactive); anything else gives `fallback`. */
static inline qos_class_t bbgpu_qos_parse(const char *value, qos_class_t fallback) {
    if (!value) return fallback;
    if (!strcmp(value, "background")) return QOS_CLASS_BACKGROUND;
    if (!strcmp(value, "utility")) return QOS_CLASS_UTILITY;
    if (!strcmp(value, "initiated")) return QOS_CLASS_USER_INITIATED;
    if (!strcmp(value, "interactive")) return QOS_CLASS_USER_INTERACTIVE;
    return fallback;
}
/* The calling thread's QoS from getenv(name), else `fallback`; QOS_CLASS_UNSPECIFIED leaves it. */
static inline void bbgpu_qos_apply_env(const char *name, qos_class_t fallback) {
    const qos_class_t qos = bbgpu_qos_parse(getenv(name), fallback);
    if (qos != QOS_CLASS_UNSPECIFIED) pthread_set_qos_class_self_np(qos, 0);
}
/* Microseconds from getenv(name) as nanoseconds; 0 when unset or not a positive number. */
static inline uint64_t bbgpu_env_us_ns(const char *name) {
    const char *value = getenv(name);
    const long us = value ? strtol(value, NULL, 10) : 0;
    return us > 0 ? (uint64_t)us * 1000u : 0;
}
```

6. Replace `bbgpu_reply_wait` with:
```c
/* Waits for the host's answer, spinning up to spin_ns before the first sleep; -1 when timeout_ns
 * passes first (the result is then unknown). */
static inline int bbgpu_reply_wait_spin(BbGpuShared *s, int slot, int64_t *result, uint64_t timeout_ns,
                                        uint64_t spin_ns) {
    const uint64_t deadline = bbgpu_now_ns() + timeout_ns;
    while (__atomic_load_n(&s->replies[slot].state, __ATOMIC_ACQUIRE) == 1) {
        const uint64_t now = bbgpu_now_ns();
        if (now >= deadline) return -1;
        bbgpu_wait_word_spin(&s->replies[slot].state, 1, deadline - now < 50000000 ? deadline - now : 50000000,
                             spin_ns);
        spin_ns = 0; /* spin once, then sleep */
    }
    *result = s->replies[slot].result;
    __atomic_fetch_and(&s->reply_slots_used, ~(1u << slot), __ATOMIC_RELEASE);
    return 0;
}
static inline int bbgpu_reply_wait(BbGpuShared *s, int slot, int64_t *result, uint64_t timeout_ns) {
    return bbgpu_reply_wait_spin(s, slot, result, timeout_ns, 0);
}
```

7. In `gpu/shim/bbport_split.cpp` `RelayFault`, the record gets its push time (the only other change there comes in Task 6):
```cpp
    const BbGpuFault fault{{BBGPU_REC_FAULT, sizeof(BbGpuFault)}, address, static_cast<u32>(slot),
                           write ? 1u : 0u, bbgpu_now_ns()};
```

- [ ] **Step 4: Run the test on both architectures**

Run:
```bash
/usr/bin/clang -arch x86_64 -arch arm64 -mmacosx-version-min=15.0 -std=c11 -O2 -g -Wall -Wextra -Werror -I. tests/test_fault_wait.c -o out/fault-wait-test && arch -x86_64 out/fault-wait-test && arch -arm64 out/fault-wait-test
```
Expected: `PASS: fault wait helpers` twice.

- [ ] **Step 5: Add it to `--test`**

In `build_macos.sh`, right after the line `arch -x86_64 out/bbgpu-rings-test`, add:
```bash
    # Spin-then-wait, QoS and environment helpers (host/bbgpu_shared.h), both architectures.
    /usr/bin/clang -arch x86_64 -arch arm64 -mmacosx-version-min=$MACOSX_DEPLOYMENT_TARGET -std=c11 -O2 -g \
        -Wall -Wextra -Werror -I. tests/test_fault_wait.c -o out/fault-wait-test
    arch -x86_64 out/fault-wait-test
    arch -arm64 out/fault-wait-test
```

- [ ] **Step 6: Full build and tests**

Run: `bash build_macos.sh 2>&1 | tail -3 && bash build_macos.sh --test 2>&1 | tail -15`
Expected: the build ends with the `Built .../out/bbgpu-host ...` line; `--test` prints `PASS: fault wait helpers` twice and no failure (the rings test checks the version on both sides, so it covers the bump).

- [ ] **Step 7: Commit**

```bash
git add host/bbgpu_shared.h gpu/shim/bbport_split.cpp tests/test_fault_wait.c build_macos.sh
git commit -m "GPU split: fault push time, spin-then-wait and QoS helpers (shared block 14)"
```

---

### Task 3: Measured pass script

**Files:**
- Create: `tools/m5_pass.sh`

**Interfaces:**
- Consumes: `tools/stall_report.py` (Task 1).
- Produces: `tools/m5_pass.sh <name> <route|stand> [VAR=value ...]` → `out/perf/<name>.log`, `out/perf/<name>.csv`, report on stdout. Needs `BB_GAME_DIR`.

- [ ] **Step 1: Write the script**

Create `tools/m5_pass.sh`:

```bash
#!/usr/bin/env bash
# SPDX-FileCopyrightText: Copyright 2026 Mark Hall
# SPDX-License-Identifier: GPL-2.0-or-later
# One measured pass for the M5 stall work (docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md):
#   BB_GAME_DIR=<game> tools/m5_pass.sh <name> <route|stand> [VAR=value ...]
# route: the benchmark's Central Yharnam route at the 60 cap (benchmark/route.pad; a fresh copy of
#        benchmark/savedata each pass).
# stand: 30 s uncapped where a save loads (BB_PERF_STAND_SAVE, a savedata folder; default
#        out/macdata-calib/user/savedata), as in the recommended-settings calibration.
# Profile: 1920x1080, MetalFX Performance. Extra VAR=value pairs go to the game (A/B switches).
# Writes out/perf/<name>.{ini,log,csv} and prints the stall report. Uses only a scratch data
# folder (out/perf/data-<name>), never ~/Library/Application Support/Bloodborne.
set -euo pipefail
cd "$(dirname "$0")/.."
name=${1:?usage: m5_pass.sh <name> <route|stand> [VAR=value ...]}
kind=${2:?route or stand}
shift 2
: "${BB_GAME_DIR:?set BB_GAME_DIR to the game folder}"
P=$PWD/out/perf
data=$P/data-$name
rm -rf "$data"
mkdir -p "$data/user" "$P/no-patches"
case $kind in
route)
    cp -R benchmark/savedata "$data/user/savedata"
    mode=(BB_BENCHMARK=traversal "BB_PAD_REPLAY=$PWD/benchmark/route.pad" BB_FPS=60)
    cap=60 timing=fixed ;;
stand)
    cp -R "${BB_PERF_STAND_SAVE:-$PWD/out/macdata-calib/user/savedata}" "$data/user/savedata"
    mode=(BB_BENCHMARK=throughput BB_BENCH_SECONDS=30 BB_BENCH_MIN_DRAWS=300 BB_FPS=uncap BB_FPS_LIMIT=0
          BB_VBLANK_HZ=480 BB_PRESENT_MODE=Immediate BB_SPIKE_MS=20.8)
    cap=0 timing=variable ;;
*)
    echo "kind: route or stand" >&2
    exit 2 ;;
esac
cat > "$P/$name.ini" <<EOF
output_res=1920x1080
standard_output_res=1920x1080
upscaler=metalfx
preset=3
sharpen=1
fps_cap=$cap
game_timing=$timing
skip_intro=1
show_fps=0
texture_compression=1
EOF
status=0
env BB_DATA_DIR="$data" BB_USER_DIR="$data/user" BB_SAVE_DIR="$data/user/savedata" BB_CONFIG="$P/$name.ini" \
    BB_BENCH_OUT="$P/$name.csv" BB_FRAME_STATS=1 BB_MODS_ENABLED=0 BB_PATCHES_DIR="$P/no-patches" \
    "${mode[@]}" "$@" bash run.sh > "$P/$name.log" 2>&1 || status=$?
grep -E '^Benchmark: (done|failed)' "$P/$name.log" | tail -1 || true
[[ $status == 0 ]] || echo "run.sh exited $status" >&2
python3 tools/stall_report.py "$P/$name.log"
```

Then: `chmod +x tools/m5_pass.sh`.

- [ ] **Step 2: Syntax check**

Run: `bash -n tools/m5_pass.sh && echo ok`
Expected: `ok`.

- [ ] **Step 3: One stand pass (Mac free, nothing else running)**

Run: `BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173' tools/m5_pass.sh check-stand stand`
Expected: `Benchmark: done; closing the window`, then a report starting `Frame stats windows: ...` with FPS around 100-115 (MetalFX Performance stand measured ~110 on 2026-12-07).

- [ ] **Step 4: One route pass**

Run: `sleep 90; BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173' tools/m5_pass.sh check-route route`
Expected: `Benchmark: done; closing the window` (the route ends when the replay ends), a report with `Frame stats windows:` around 60 FPS and a spike table. If it prints `Benchmark: failed`, read the last 30 lines of `out/perf/check-route.log` and fix the script's environment before going on (DESIGN_BENCHMARK.md lists what the launcher passes).

- [ ] **Step 5: Commit**

```bash
git add tools/m5_pass.sh
git commit -m "tools: m5_pass.sh, one measured route or stand pass with the stall report"
```

---

### Task 4: Fault breakdown in the spike line

**Files:**
- Modify: `host/main.c` (`fault_thread`, ~line 184)
- Modify: `host/host_runtime.c` (`runtime_memory_gpu_protect`, ~line 285)
- Modify: `gpu/shadps4/core/libraries/videoout/driver.cpp` (`FrameTrace` ~line 342, `SpikeCounters` ~line 356, spike `printf` ~line 576)

**Interfaces:**
- Consumes: `BbGpuFault.pushed_ns`, `BbGpuShared.fault_pickup_ns/fault_work_ns/fault_protect_ns` (Task 2); `tools/stall_report.py` reads `host pickup`, `locks+work`, `protect relay` (Task 1).
- Produces: `__thread uint64_t bbgpu_fault_protect_ns` (host_runtime.c); spike line text `game: N GPU page faults, X ms waited (host pickup A, locks+work B, protect relay C); on CPU: ...`.

- [ ] **Step 1: Protect relay time per thread (host_runtime.c)**

Replace `runtime_memory_gpu_protect` with:

```c
/* Protect relay time on the calling thread (ns, added up): main.c's fault thread zeroes it before
 * each fault and reads it after (the fault breakdown). */
__thread uint64_t bbgpu_fault_protect_ns;
void runtime_memory_gpu_protect(uintptr_t address, uint64_t size, int read, int write) {
    const uint64_t start = bbgpu_now_ns();
    pthread_mutex_lock(&protect_lock);
    const uint32_t seq = ++protect_seq;
    const BbGpuProtect record = {{BBGPU_REC_PROTECT, sizeof record}, address, size, (uint32_t)read, (uint32_t)write, seq, 0};
    while (bbgpu_ring_push(g_shared, &g_shared->protect, &record, UINT64_C(1000000000))) game_alive_or_exit();
    pthread_mutex_unlock(&protect_lock);
    for (;;) {
        const uint32_t done = __atomic_load_n(&g_shared->protect_done, __ATOMIC_ACQUIRE);
        if ((int32_t)(done - seq) >= 0) break;
        if (bbgpu_wait_word(&g_shared->protect_done, done, UINT64_C(1000000000))) game_alive_or_exit();
    }
    bbgpu_fault_protect_ns += bbgpu_now_ns() - start;
}
```

- [ ] **Step 2: Breakdown on the fault thread (main.c)**

Replace `fault_thread` with:

```c
extern __thread uint64_t bbgpu_fault_protect_ns; /* host_runtime.c */
static void *fault_thread(void *unused) {
    (void)unused;
    BbGpuShared *s = g_shared;
    for (;;) {
        const BbGpuRecord *r = bbgpu_ring_peek(s, &s->faults, UINT64_C(1000000000));
        if (!r) continue;
        const BbGpuFault fault = *(const BbGpuFault *)r;
        bbgpu_ring_pop(&s->faults, r);
        const uint64_t picked = bbgpu_now_ns();
        bbgpu_fault_protect_ns = 0;
        const int handled = __atomic_load_n(&started, __ATOMIC_ACQUIRE) ? bbgpu_host_fault(fault.address, (int)fault.write) : 0;
        const uint64_t spent = bbgpu_now_ns() - picked;
        const uint64_t protect = bbgpu_fault_protect_ns < spent ? bbgpu_fault_protect_ns : spent;
        if (fault.pushed_ns && picked > fault.pushed_ns)
            __atomic_add_fetch(&s->fault_pickup_ns, picked - fault.pushed_ns, __ATOMIC_RELAXED);
        __atomic_add_fetch(&s->fault_protect_ns, protect, __ATOMIC_RELAXED);
        __atomic_add_fetch(&s->fault_work_ns, spent - protect, __ATOMIC_RELAXED);
        bbgpu_reply_send(s, fault.slot, handled);
    }
    return NULL;
}
```

- [ ] **Step 3: The spike line (driver.cpp)**

1. In `struct FrameTrace`, extend the `double` list: after `game_busiest_ms;` change the declaration to end with `game_busiest_ms, fault_pickup_ms, fault_work_ms, fault_protect_ms;`.
2. In `SpikeCounters`, the enum becomes:
```cpp
    enum : u32 { GpuCpu, Preempted, Draws, RecBusy, RecIdle, Ahead, Drain, HostCopies,
                 CompileWait, Compiles, GpuDone, GameFaults, GameFaultNs, GameMainCpu,
                 GameFlipCpu, FaultPickup, FaultWork, FaultProtect, Count };
```
3. In `Read`, after the `v[GameFlipCpu] = ...` line:
```cpp
        v[FaultPickup] = shared ? __atomic_load_n(&shared->fault_pickup_ns, __ATOMIC_RELAXED) : 0;
        v[FaultWork] = shared ? __atomic_load_n(&shared->fault_work_ns, __ATOMIC_RELAXED) : 0;
        v[FaultProtect] = shared ? __atomic_load_n(&shared->fault_protect_ns, __ATOMIC_RELAXED) : 0;
```
4. In `Fill`, after `t.game_flip_cpu_ms = d[GameFlipCpu] / 1e6;`:
```cpp
        t.fault_pickup_ms = d[FaultPickup] / 1e6;
        t.fault_work_ms = d[FaultWork] / 1e6;
        t.fault_protect_ms = d[FaultProtect] / 1e6;
```
5. In the spike `printf`, change the format piece `"(%.1f ms waited) | game: %llu GPU page faults, %.1f ms waited; on CPU: main "` to `"(%.1f ms waited) | game: %llu GPU page faults, %.1f ms waited (host pickup %.1f, locks+work %.1f, protect relay %.1f); on CPU: main "`, and in the arguments change `static_cast<unsigned long long>(t.game_faults), t.game_fault_ms,` to `static_cast<unsigned long long>(t.game_faults), t.game_fault_ms, t.fault_pickup_ms, t.fault_work_ms, t.fault_protect_ms,`.

- [ ] **Step 4: Build and tests**

Run: `bash build_macos.sh 2>&1 | tail -3 && bash build_macos.sh --test 2>&1 | tail -8`
Expected: build succeeds (`-Wformat` would flag a mismatched printf); tests pass.

- [ ] **Step 5: See the breakdown in a real pass**

Run: `BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173' tools/m5_pass.sh check-split route`
Expected: spike lines in `out/perf/check-split.log` contain `(host pickup `, and the report ends with a `Fault wait split: host pickup ... ms, locks+work ... ms, protect relay ... ms, reply and game side ... ms` line whose four parts add up to the spikes' total fault wait.

- [ ] **Step 6: Commit**

```bash
git add host/main.c host/host_runtime.c gpu/shadps4/core/libraries/videoout/driver.cpp
git commit -m "GPU split: fault wait split in the spike line (host pickup, locks+work, protect relay)"
```

---

### Task 5: Baseline (scripted, then the user's play)

**Files:**
- Modify: `docs/FINDINGS.md` (new section after "2026-12-07: what buys headroom on the M5")

- [ ] **Step 1: Scripted baseline, A B A B**

The Mac must be free. Run:
```bash
export BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173'
tools/m5_pass.sh base-route-1 route; sleep 90
tools/m5_pass.sh base-stand-1 stand; sleep 90
tools/m5_pass.sh base-route-2 route; sleep 90
tools/m5_pass.sh base-stand-2 stand
```
Expected: four reports; the two route runs within a few percent of each other in `Frame stats windows` median FPS and spike counts (if not, the scene is too noisy: note it and use the mean of both).

- [ ] **Step 2: Package a build for the user's play**

The game must not be running. Run: `bash scripts/macos/package_app.sh 0.5.17-perf0 2>&1 | tail -2`
Expected: `Built .../dist/Bloodborne.app (...) and .../dist/Bloodborne-macOS-0.5.17-perf0.zip`.

- [ ] **Step 3: The user plays ~10 minutes (user step)**

Ask the user to quit the game and launcher, then start the app with frame stats:
```bash
open -n --env BB_FRAME_STATS=1 dist/Bloodborne.app
```
and play ~10 minutes where the dips happen, at 1080p MetalFX Performance, 60 cap, plugged in. Then:
`python3 tools/stall_report.py ~/Library/Logs/Bloodborne/game.log`
Expected: a report with the `Fault wait split` line.

- [ ] **Step 4: Record the baseline in FINDINGS**

Add a section `### 2026-12-XX: M5 stall baseline (perf-m5-stalls, Milestone 0)` (use the real date) with: build commit; for each of route ×2, stand ×2 and the user's play: Frame stats windows (median, lowest, under 57, under 50), spikes printed and over 50 ms, the cause table, the fault wait median/p90, and the fault wait split. End with one line naming the largest part of the split (pickup, locks+work, protect relay, or reply and game side): it decides between F1 (pickup / reply), F2 (locks+work) and F3 (protect relay) for the next plan.

- [ ] **Step 5: Commit**

```bash
git add docs/FINDINGS.md
git commit -m "FINDINGS: M5 stall baseline with the fault wait split"
```

---

### Task 6: F1, fault-path priority and spin

**Files:**
- Modify: `host/main.c` (`fault_thread` start)
- Modify: `gpu/shim/bbport_split.cpp` (`bb:GpuProtect` thread start; `RelayFault` reply wait)
- Modify: `host/host_runtime.c` (`runtime_memory_gpu_protect` acknowledgement wait)
- Modify: `docs/FINDINGS.md`

**Interfaces:**
- Consumes: `bbgpu_qos_apply_env`, `bbgpu_env_us_ns`, `bbgpu_wait_word_spin`, `bbgpu_reply_wait_spin` (Task 2).
- Produces: `BB_FAULT_QOS` (`background|utility|initiated|interactive`; unset = unchanged) for the host fault thread and the game's `bb:GpuProtect`; `BB_FAULT_SPIN_US` (unset = 0) for the faulting thread's reply wait and the host's protect acknowledgement wait.

- [ ] **Step 1: QoS on both threads**

In `host/main.c` `fault_thread`, first statement after `(void)unused;`:
```c
    bbgpu_qos_apply_env("BB_FAULT_QOS", QOS_CLASS_UNSPECIFIED);
```
In `gpu/shim/bbport_split.cpp` `InitRemote`, right after `Common::SetCurrentThreadName("bb:GpuProtect");`:
```cpp
        bbgpu_qos_apply_env("BB_FAULT_QOS", QOS_CLASS_UNSPECIFIED);
```

- [ ] **Step 2: Spin on the reply (game side)**

In `RelayFault`, replace the reply loop:
```cpp
    static const u64 spin_ns = bbgpu_env_us_ns("BB_FAULT_SPIN_US");
    s64 handled = 0;
    while (bbgpu_reply_wait_spin(g_shared, slot, &handled, Second, spin_ns) != 0) {
        if (!PeerAlive(g_shared->host_pid)) {
            PeerLost("GPU host");
        }
    }
```

- [ ] **Step 3: Spin on the acknowledgement (host side)**

In `runtime_memory_gpu_protect` (host_runtime.c, as rewritten in Task 4), replace the `for (;;)` loop with:
```c
    static uint64_t spin_ns = UINT64_MAX; /* read once; a racing first read sets the same value */
    if (spin_ns == UINT64_MAX) spin_ns = bbgpu_env_us_ns("BB_FAULT_SPIN_US");
    uint64_t spin = spin_ns;
    for (;;) {
        const uint32_t done = __atomic_load_n(&g_shared->protect_done, __ATOMIC_ACQUIRE);
        if ((int32_t)(done - seq) >= 0) break;
        if (bbgpu_wait_word_spin(&g_shared->protect_done, done, UINT64_C(1000000000), spin)) game_alive_or_exit();
        spin = 0;
    }
```

- [ ] **Step 4: Build and tests**

Run: `bash build_macos.sh 2>&1 | tail -3 && bash build_macos.sh --test 2>&1 | tail -8`
Expected: success.

- [ ] **Step 5: A/B on the route (Mac free)**

Run:
```bash
export BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173'
tools/m5_pass.sh f1-off-1 route; sleep 90
tools/m5_pass.sh f1-on-1 route BB_FAULT_QOS=interactive BB_FAULT_SPIN_US=50; sleep 90
tools/m5_pass.sh f1-off-2 route; sleep 90
tools/m5_pass.sh f1-on-2 route BB_FAULT_QOS=interactive BB_FAULT_SPIN_US=50; sleep 90
tools/m5_pass.sh f1-qos-only route BB_FAULT_QOS=interactive; sleep 90
tools/m5_pass.sh f1-spin-only route BB_FAULT_SPIN_US=50
```
Expected: six reports. Compare `fault` spike count, `Fault wait in spikes` median, the split's `host pickup` and `reply and game side` parts, and Frame stats windows under 57.

- [ ] **Step 6: Make the winner the default (only if it wins)**

F1 wins if, in both on/off pairs, the median fault wait in spikes and the count of `fault` spikes both drop by at least 10% with Frame stats median FPS not lower. If QoS wins: change both `bbgpu_qos_apply_env("BB_FAULT_QOS", QOS_CLASS_UNSPECIFIED)` calls to `bbgpu_qos_apply_env("BB_FAULT_QOS", QOS_CLASS_USER_INTERACTIVE)`. If spin wins: change both reads to a 50 µs default:
```c
    const char *spin_env = getenv("BB_FAULT_SPIN_US");
    if (spin_ns == UINT64_MAX) spin_ns = spin_env ? bbgpu_env_us_ns("BB_FAULT_SPIN_US") : 50000;
```
(host_runtime.c) and
```cpp
    static const u64 spin_ns = std::getenv("BB_FAULT_SPIN_US") ? bbgpu_env_us_ns("BB_FAULT_SPIN_US") : 50000;
```
(bbport_split.cpp; add `#include <cstdlib>` if missing). `BB_FAULT_QOS=` with an unknown value (e.g. `off`) or `BB_FAULT_SPIN_US=0` then turns them off. Rebuild and rerun `--test`. If neither wins, leave the defaults off.

- [ ] **Step 7: FINDINGS and commit**

Add `### 2026-12-XX: F1, fault-path QoS and spin (M5)` with the six runs' numbers (same fields as the baseline) and the decision. Then:
```bash
git add host/main.c host/host_runtime.c gpu/shim/bbport_split.cpp docs/FINDINGS.md
git commit -m "GPU split: fault-path QoS and spin (BB_FAULT_QOS, BB_FAULT_SPIN_US) with the M5 A/B"
```

---

### Task 7: Thread QoS for the M5's core mix

**Files:**
- Modify: `gpu/shadps4/video_core/renderer_vulkan/vk_draw_prep.cpp:306,360` (the two `BbThreads::MakeBackground();`)
- Modify: `gpu/shadps4/video_core/renderer_vulkan/vk_draw_pipe.h:202` (`Run`)
- Modify: `host/main.c` (`ring_thread` start)
- Modify: `src/runtime_thread.c` (`runtime_thread_qos_boosted`, `apply_host_qos`, `runtime_thread_attach_main`)
- Modify: `tests/test_runtime.c:723-736`
- Modify: `docs/FINDINGS.md`

**Interfaces:**
- Consumes: `bbgpu_qos_apply_env` (Task 2).
- Produces: `BB_PREP_QOS` (draw preparation workers and scanner; unset = background, as today), `BB_RENDER_QOS` (host GPU command thread `ring_thread` and `bb:DrawRec`; unset = unchanged), `BB_GAME_QOS=1` (game threads `main` and `GXRenderThread` at user interactive). `int runtime_thread_qos_boosted(const char *name, int prio, int game_threads)`.

- [ ] **Step 1: Update the rule's test first**

In `tests/test_runtime.c`, replace the declaration and the test function:
```c
extern int runtime_thread_qos_boosted(const char *name,int prio,int game_threads);
/* The QoS boost is for FMOD's threads only (the game's job workers share the 256 band), plus the
 * game's main and GXRenderThread when BB_GAME_QOS=1 (game_threads). */
static void test_thread_qos_rule(void) {
    assert(runtime_thread_qos_boosted("FMOD mixer thread",256,0));
    assert(runtime_thread_qos_boosted("FMOD stream thread",265,0));
    assert(runtime_thread_qos_boosted("FMOD AudioOut",1,0));
    assert(runtime_thread_qos_boosted("FMOD file thread",320,0));
    assert(!runtime_thread_qos_boosted("EzWorkPool_Type0",256,0));
    assert(!runtime_thread_qos_boosted("FMOD mixer thread",321,0));
    assert(!runtime_thread_qos_boosted("FMOD mixer thread",700,0));
    assert(!runtime_thread_qos_boosted("FMOD mixer thread",0,0));
    assert(!runtime_thread_qos_boosted("",256,0));
    assert(!runtime_thread_qos_boosted(NULL,256,0));
    assert(!runtime_thread_qos_boosted("main",0,0));
    assert(!runtime_thread_qos_boosted("GXRenderThread",700,0));
    assert(runtime_thread_qos_boosted("main",0,1));
    assert(runtime_thread_qos_boosted("GXRenderThread",700,1));
    assert(!runtime_thread_qos_boosted("EzWorkPool_Type0",256,1));
    assert(!runtime_thread_qos_boosted(NULL,0,1));
}
```

- [ ] **Step 2: See it fail**

Run: `bash build_macos.sh --test 2>&1 | grep -m3 -E "error|runtime_thread_qos_boosted"`
Expected: a compile error, too many arguments to `runtime_thread_qos_boosted` (or conflicting types).

- [ ] **Step 3: The game side (runtime_thread.c)**

Replace `runtime_thread_qos_boosted`:
```c
int runtime_thread_qos_boosted(const char *name,int prio,int game_threads) {
    if (!name) return 0;
    if (game_threads && (!strcmp(name,"main") || !strcmp(name,"GXRenderThread"))) return 1;
    return !strncmp(name,"FMOD",4) && prio>0 && prio<=320;
}
```
Replace `apply_host_qos`:
```c
static void apply_host_qos(const GuestThread *t) {
#ifdef __APPLE__
    static int enabled=-1, game=-1;
    if (enabled<0) { const char *e=getenv("BB_THREAD_QOS"); enabled=!(e && !strcmp(e,"0")); }
    if (game<0) { const char *e=getenv("BB_GAME_QOS"); game=e && !strcmp(e,"1"); }
    if (enabled && runtime_thread_qos_boosted(t->name,t->attr.prio,game))
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0);
#else
    (void)t;
#endif
}
```
The main thread never goes through `host_start`, so `runtime_thread_attach_main` calls it too. Before `void runtime_thread_attach_main(void) {` add the forward declaration `static void apply_host_qos(const GuestThread *t);`, and at the end of `runtime_thread_attach_main` (after its `printf`) add `apply_host_qos(t);`.

- [ ] **Step 4: The GPU host side**

`vk_draw_prep.cpp`: add `#include "host/bbgpu_shared.h"` after `#include "bbport_toggles.h"`, and replace each of the two `BbThreads::MakeBackground();` lines (ScannerLoop and WorkerLoop) with:
```cpp
    bbgpu_qos_apply_env("BB_PREP_QOS", QOS_CLASS_BACKGROUND); // BACKGROUND = MakeBackground's class
```
`vk_draw_pipe.h`: add `#include "host/bbgpu_shared.h"` after `#include "bbport_threads.h"`, and right after `Common::SetCurrentThreadName("bb:DrawRec");` add:
```cpp
        bbgpu_qos_apply_env("BB_RENDER_QOS", QOS_CLASS_UNSPECIFIED);
```
`host/main.c` `ring_thread`: first statement after `(void)unused;`:
```c
    bbgpu_qos_apply_env("BB_RENDER_QOS", QOS_CLASS_UNSPECIFIED);
```

- [ ] **Step 5: Build and tests**

Run: `bash build_macos.sh 2>&1 | tail -3 && bash build_macos.sh --test 2>&1 | tail -8`
Expected: success, runtime test passes with the new rule.

- [ ] **Step 6: A/B on the route (Mac free)**

Run (each against the same off baseline, alternating):
```bash
export BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173'
tools/m5_pass.sh qos-off-1 route; sleep 90
tools/m5_pass.sh qos-prep-utility route BB_PREP_QOS=utility; sleep 90
tools/m5_pass.sh qos-prep-initiated route BB_PREP_QOS=initiated; sleep 90
tools/m5_pass.sh qos-render route BB_RENDER_QOS=interactive; sleep 90
tools/m5_pass.sh qos-game route BB_GAME_QOS=1; sleep 90
tools/m5_pass.sh qos-off-2 route; sleep 90
tools/m5_pass.sh qos-all route BB_PREP_QOS=initiated BB_RENDER_QOS=interactive BB_GAME_QOS=1
```
Expected: seven reports. Compare spikes printed, `main_thread`/`other_thread`/`fault` rows, Frame stats windows under 57, median FPS.

- [ ] **Step 7: Battery check (user step) for any candidate default**

For the best combination, ask the user to unplug the Mac, then run its route pass and `qos-off` once more on battery. A candidate stays only if it also wins on battery (macOS throttles background QoS harder there).

- [ ] **Step 8: Defaults (only what won on AC and battery)**

For each winning switch, change its fallback in code: `BB_PREP_QOS` fallback `QOS_CLASS_BACKGROUND` → the winning class (`QOS_CLASS_UTILITY` or `QOS_CLASS_USER_INITIATED`) in both `vk_draw_prep.cpp` calls; `BB_RENDER_QOS` fallback `QOS_CLASS_UNSPECIFIED` → `QOS_CLASS_USER_INTERACTIVE` in both calls; `BB_GAME_QOS` default on: in `apply_host_qos` use `game=!(e && !strcmp(e,"0"));`. Rebuild, rerun `--test`.

- [ ] **Step 9: FINDINGS and commit**

Add `### 2026-12-XX: thread QoS on the M5 (4 P + 6 E cores)` with every run's numbers, the battery check and the decision. Then:
```bash
git add gpu/shadps4/video_core/renderer_vulkan/vk_draw_prep.cpp gpu/shadps4/video_core/renderer_vulkan/vk_draw_pipe.h host/main.c src/runtime_thread.c tests/test_runtime.c docs/FINDINGS.md
git commit -m "Threads: QoS switches for draw preparation, render and game threads (BB_PREP_QOS, BB_RENDER_QOS, BB_GAME_QOS) with the M5 A/B"
```

---

### Task 8: Drawables and full screen

**Files:**
- Modify: `docs/FINDINGS.md`
- Modify (only if three drawables win): `gpu/shadps4/video_core/renderer_vulkan/vk_presenter.cpp:58-67`

No new switch: `BB_SWAPCHAIN_IMAGES=2|3` already overrides the drawable count (vk_presenter.cpp).

- [ ] **Step 1: A/B windowed (Mac free)**

```bash
export BB_GAME_DIR='/Users/angeloresplandes/Documents/Bloodborne/CUSA03173'
tools/m5_pass.sh draw2-1 route; sleep 90
tools/m5_pass.sh draw3-1 route BB_SWAPCHAIN_IMAGES=3; sleep 90
tools/m5_pass.sh draw2-2 route; sleep 90
tools/m5_pass.sh draw3-2 route BB_SWAPCHAIN_IMAGES=3
```
Expected: compare the `drawable` row and Frame stats windows under 57.

- [ ] **Step 2: Full screen and input feel (user step)**

Scripted runs cannot enter full screen without the user at the Mac. Ask the user to play ~5 minutes in full screen (⌃⌘F) and ~5 minutes windowed with `open -n --env BB_FRAME_STATS=1 dist/Bloodborne.app` (rebuild the package first if Tasks 6-7 changed defaults), and, if three drawables won in Step 1, ~5 minutes windowed with `--env BB_SWAPCHAIN_IMAGES=3` too, saying whether the controls feel slower. Read each session with `tools/stall_report.py` (session logs: `ls -t ~/Library/Logs/Bloodborne/game-*.log`).

- [ ] **Step 3: Default (only if three drawables win and the user feels no extra lag)**

In `vk_presenter.cpp`, keep the 60 cap's two drawables everywhere except Macs whose GPU has fewer than 10 cores. Replace `config.max_drawables = limit == 0 || limit > 60 ? 3 : 2;` with:
```cpp
    // Base chips (8-core GPU M5 Air, 2026-12-XX FINDINGS): a frame that misses the refresh also
    // holds the next nextDrawable with two, so they get three at the 60 cap too.
    config.max_drawables = limit == 0 || limit > 60 || BbGpuCoreCount() < 10 ? 3 : 2;
```
and add above `GetLayerConfig` (or the function this code is in):
```cpp
// GPU cores from IOKit's AGXAccelerator "gpu-core-count" (0 if unknown).
static u32 BbGpuCoreCount() {
    static const u32 cores = [] {
        u32 count = 0;
        io_iterator_t it = 0;
        if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("AGXAccelerator"), &it) == KERN_SUCCESS) {
            for (io_object_t service; (service = IOIteratorNext(it)); IOObjectRelease(service)) {
                if (CFTypeRef value = IORegistryEntryCreateCFProperty(service, CFSTR("gpu-core-count"), kCFAllocatorDefault, 0)) {
                    if (CFGetTypeID(value) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)value, kCFNumberSInt32Type, &count);
                    CFRelease(value);
                }
            }
            IOObjectRelease(it);
        }
        return count;
    }();
    return cores;
}
```
with `#include <IOKit/IOKitLib.h>` and `#include <CoreFoundation/CoreFoundation.h>` at the top of vk_presenter.cpp (the host already links IOKit for the window; if the link fails, add `-framework IOKit` where `host/` links its frameworks in `scripts/macos/build_gpu_arm64.sh`). Unknown core count (0) counts as a base chip. Rebuild and run `--test`.

- [ ] **Step 4: FINDINGS and commit**

Add `### 2026-12-XX: drawables and full screen on the M5` with the numbers, the user's feel and the decision.
```bash
git add docs/FINDINGS.md gpu/shadps4/video_core/renderer_vulkan/vk_presenter.cpp
git commit -m "Present: drawables on a base M5 measured (BB_SWAPCHAIN_IMAGES A/B, full screen)"
```

---

### Task 9: Milestone 1 check with the user, inputs for the next plan

**Files:**
- Modify: `docs/FINDINGS.md`
- Modify: `docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md` (Status line only)

- [ ] **Step 1: Package the build with the new defaults**

Game not running. `bash scripts/macos/package_app.sh 0.5.17-perf1 2>&1 | tail -2`
Expected: `Built .../dist/Bloodborne-macOS-0.5.17-perf1.zip`.

- [ ] **Step 2: The user plays ~10 minutes (user step)**

Same area and settings as Task 5 Step 3, with `open -n --env BB_FRAME_STATS=1 dist/Bloodborne.app`. Then `python3 tools/stall_report.py ~/Library/Logs/Bloodborne/game.log`.

- [ ] **Step 3: Compare against the goal**

Goal (spec): no Frame stats window under ~57 FPS in normal play, far fewer frames over 50 ms. Write `### 2026-12-XX: M5 Milestone 1 result` in FINDINGS: baseline play vs this play (windows under 57/50, spikes over 50 ms, cause table, fault wait split), and which part of the split now dominates.

- [ ] **Step 4: Decide the next plan's scope and record it**

From the split: `locks+work` largest → next plan is F2 (deferred invalidation); `protect relay` largest → F3 (game-side unprotect for buffer-only pages); many faults per frame with all parts small → F4 (hot pages); `area_load` or `compile` rows large → area loads; `gpu_ahead`/`drawable` with GPU busy → GPU fixed cost. If the goal is met, the work stops. Update the spec's Status line to `Milestone 1 done (<date>); next: <the chosen part>` and commit:
```bash
git add docs/FINDINGS.md docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md
git commit -m "FINDINGS: M5 Milestone 1 result; next step chosen from the fault wait split"
```
