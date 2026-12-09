# 8 GB Macs: memory pressure and play validation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make the game playable on 8 GB Macs without sliding into swap, proven first on a simulated 8 GB Mac (the 16 GB M5) and then on a real one (the MacBook Air M1 8 GB from the crash reports).

**Architecture:** The start fix (branch `small-mac-8gb`, FINDINGS 2026-12-08 "8 GB Macs start") lets the game run with 4 GiB Metal buffers. What is left is memory: on the 16 GB M5 the game held 3.4 GB, the GPU host 5.0 GB (3.45 GB resident guest buffers, 2.0 GB images, 0.85 GB malloc), and images grew to 3.4 GB in a long session (FINDINGS 2026-12-08 "memory accounting"). An 8 GB Mac cannot hold that beside macOS. This plan (1) builds an 8 GB simulation on the M5 (locked memory + Metal's 8 GB wired limit + 4 GiB buffers), (2) measures a baseline, (3) turns on, for 8 GB Macs only, the two reductions that already exist behind switches (image cap, memory-pressure reaction) and tries one new one (guest buffers out of the residency set), each kept only if an A/B with the simulation improves, (4) has the M1 owner play a test build, and (5) sets the launcher's 8 GB advice from those results.

**Tech Stack:** C11 (tools/mem_ballast.c), bash 3.2 (`/bin/bash` on macOS: no bash-4 features), Python 3 unittest, C++20 (GPU library, header-only budget code), Swift (launcher).

## Global Constraints

- Branch `small-mac-8gb` (holds the uncommitted start fix: Task 1 commits it). One commit per task unless a task says otherwise. Never push, merge, tag or publish a release without the user's explicit yes in chat.
- Every reduction sits behind an environment variable and becomes the 8 GB default only if the simulated route improves in two passes, each between reference passes, and Macs with more than 8 GB keep today's behaviour (their unit-test expectations do not change).
- Results go to `docs/FINDINGS.md`; open items to `docs/MACOS_BACKLOG.md` (section 1, Stability).
- Scratch data only: `tools/m5_pass.sh` uses `out/perf/data-<name>`; never run anything against `~/Library/Application Support/Bloodborne`.
- `sudo sysctl iogpu.wired_limit_mb=…` is the user's to run (it changes a system setting). Restore with `sudo sysctl iogpu.wired_limit_mb=0` when the simulation passes are done (it also resets at reboot).
- Never attach lldb/debugserver to the Rosetta (x86-64) process. Never send signals to guest threads. No builds and no `scripts/macos/package_app.sh` while the game runs.
- About 90 s between passes (the M5 Air throttles as it heats: FINDINGS 2026-12-08 "image-cap A/B stopped"); browser and heavy apps closed during passes.
- Never commit game files, `out/`, `deps/`, or the `gpu/third_party/fsr-vulkan` submodule change. `BB_GAME_DIR` only on the command line.
- Code, comments, commit messages and docs in English; chat with the user in Portuguese. New files start with the two SPDX lines (`Copyright 2026 Mark Hall`, `GPL-2.0-or-later`).
- The simulated 8 GB Mac: `iogpu.wired_limit_mb=5461` (8 GiB × 2/3, macOS's default for Macs up to 36 GB), `BB_MAX_BUFFER_GIB=4` (the M1's logged limit), `BB_GC_BUDGET_MB=5461` (texture marks from that working set), and `hw.memsize − 8 GiB` locked by `out/mem_ballast --lock`. When the M1's first log with the fixed build shows its real "Metal working set N MiB" (`GPU memory at start` line), use N instead of 5461 everywhere.

## Pass targets

- **Simulation (M5, `SMALL_MAC=8 OUTPUT=1280x720 PRESET=3`, route, 60 cap):** FPS median ≥ 57, at most 5 Frame stats windows under 50, swap peak ≤ 1.5 GB, decompression median ≤ 50 MB/s. (The M5's GPU is fast at 720p, so FPS drops here are memory, not GPU.)
- **Real M1 8 GB (720p, MetalFX Performance, 30 cap, 15 minutes of play):** FPS median ≥ 29, at most 5% of windows under 25, no crash, swap peak ≤ 2 GB. At the 60 cap: recorded, no target.

## File structure

| File | Change |
|---|---|
| `gpu/shadps4/video_core/buffer_cache/buffer_cache.{cpp,h}`, `tests/test_arena_layout.cpp`, `gpu/CMakeLists.txt`, `docs/FINDINGS.md`, `docs/MACOS_BACKLOG.md` | Task 1: the start fix as it is in the working tree |
| `tools/mem_ballast.c`, `tests/test_mem_ballast.py` | Task 2: `--lock` (mlock'd, incompressible) |
| `tools/m5_pass.sh`, `tests/test_mem_ballast.py` | Task 3: `SMALL_MAC=8`, `OUTPUT=WxH`, wired-memory sampling |
| `gpu/shim/bbport_image_budget.h`, `tests/test_image_budget.cpp` | Task 5: image cap on 8 GB Macs |
| `gpu/shim/bbport_memory_pressure.{h,cpp}`, `tests/test_image_budget.cpp` | Task 6: pressure reaction on by default on 8 GB Macs |
| `gpu/shadps4/video_core/buffer_cache/buffer_cache.cpp` | Task 7: `BB_ARENA_RESIDENT=0` spike |
| `launcher/Model/Recommendation.swift`, `launcher/Tests/main.swift`, `README.md` | Task 10: 8 GB advice |

---

### Task 1: Commit the start fix

**Files:** the six files `git status` lists on `small-mac-8gb` (see File structure).

**Interfaces:**
- Produces: `BB_MAX_BUFFER_MIB` (testing), `arena-layout-test [8gb|split]`, `BufferCache::legacy_fits` / `max_chunk_bytes`. Later tasks use `BB_MAX_BUFFER_GIB=4`.

- [ ] **Step 1: Run the tests the fix touches**

```bash
cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port
ninja -C out/gpu-arm64 arena-layout-test index-offset-test chunk-table-test
mkdir -p /tmp/bb-gpu-user
for m in "" 8gb split; do BB_GPU_USER_DIR=/tmp/bb-gpu-user out/gpu-arm64/arena-layout-test $m | tail -1; done
BB_GPU_USER_DIR=/tmp/bb-gpu-user out/gpu-arm64/index-offset-test | tail -1
out/gpu-arm64/chunk-table-test | tail -1
```

Expected: every run ends with `0 failures`.

- [ ] **Step 2: Commit**

```bash
git add gpu/CMakeLists.txt gpu/shadps4/video_core/buffer_cache/buffer_cache.cpp \
    gpu/shadps4/video_core/buffer_cache/buffer_cache.h tests/test_arena_layout.cpp \
    docs/FINDINGS.md docs/MACOS_BACKLOG.md
git commit -m "Start on 8 GB Macs: the 5 GiB Metal buffer is needed by the legacy layout only

runs keeps the 6 GiB arena with buffers of at most the largest Metal buffer
(split when larger); the step back from span is runs where legacy cannot fit;
the texture budget charges the buffers as they are there. arena-layout-test
gains 8gb and split modes; it and index-offset-test build again (repo root
on their include path)."
```

---

### Task 2: A locked ballast

The existing ballast is compressible on purpose (a browser stand-in). An 8 GB Mac has 8 GB of RAM, not 16 GB with a compressor: locked pages are taken out of the Mac for good.

**Files:**
- Modify: `tools/mem_ballast.c`
- Test: `tests/test_mem_ballast.py`

**Interfaces:**
- Produces: `out/mem_ballast --lock <GB>` prints `ready <bytes> locked` once the pages are written and wired; exits 2 with `usage: mem_ballast [--lock] <GB>` on bad arguments. Task 3 starts it.

- [ ] **Step 1: Write the failing tests** (add to class `MemBallast` in `tests/test_mem_ballast.py`, and change the usage assertion)

```python
    def test_lock_wires_its_pages(self):
        p = subprocess.Popen([str(BALLAST), '--lock', '0.25'], stdout=subprocess.PIPE, text=True)
        try:
            self.assertEqual(p.stdout.readline(), f'ready {256 * MiB} locked\n')
            self.assertGreater(rss_bytes(p.pid), 200 * MiB)
            p.send_signal(signal.SIGTERM)
            self.assertEqual(p.wait(timeout=5), 0)
        finally:
            if p.poll() is None:
                p.kill()
                p.wait()

    def test_rejects_bad_lock_arguments(self):
        for args in (['--lock'], ['--lock', '0'], ['--lock', '1', '2'], ['--lok', '1']):
            with self.subTest(args=args):
                r = subprocess.run([str(BALLAST), *args], capture_output=True, text=True)
                self.assertEqual(r.returncode, 2)
                self.assertIn('usage: mem_ballast [--lock] <GB>', r.stderr)
```

In `test_rejects_bad_sizes`, change `self.assertIn('usage: mem_ballast', r.stderr)` to `self.assertIn('usage: mem_ballast [--lock] <GB>', r.stderr)`.

- [ ] **Step 2: Run them to see them fail**

```bash
cd /Users/angeloresplandes/Documents/Projetos/bloodborne/bloodborne_mac_port
PYTHONPATH=tests python3 -m unittest test_mem_ballast -v
```

Expected: `test_lock_wires_its_pages` FAIL (usage error, exit 2), `test_rejects_bad_lock_arguments` and `test_rejects_bad_sizes` FAIL (old usage text).

- [ ] **Step 3: Implement** — in `tools/mem_ballast.c`:

Header comment, after the first line, add:

```c
// --lock: also mlock the pages (wired: neither compressed nor swapped), a stand-in for memory a
// smaller Mac does not have (tools/m5_pass.sh SMALL_MAC=8).
```

Add `#include <string.h>` after `#include <stdlib.h>`. Replace the start of `main` up to the size check with:

```c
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
```

After the fill loop (`if (stop) return 0;`) and before the `ready` line:

```c
    if (lock && mlock(mem, bytes) != 0) {
        perror("mem_ballast: mlock");
        return 1;
    }
    printf("ready %zu%s\n", bytes, lock ? " locked" : "");
```

(and delete the old `printf("ready %zu\n", bytes);`).

- [ ] **Step 4: Build and run the tests**

```bash
/usr/bin/clang -arch arm64 -mmacosx-version-min=15.0 -std=c11 -O2 -g -Wall -Wextra -Werror \
    tools/mem_ballast.c -o out/mem_ballast
PYTHONPATH=tests python3 -m unittest test_mem_ballast -v
```

Expected: all PASS.

- [ ] **Step 5: Commit**

```bash
git add tools/mem_ballast.c tests/test_mem_ballast.py
git commit -m "mem_ballast --lock: wired pages, a stand-in for memory a smaller Mac lacks"
```

---

### Task 3: A simulated 8 GB Mac in m5_pass.sh

**Files:**
- Modify: `tools/m5_pass.sh`
- Test: `tests/test_mem_ballast.py` (class `M5PassBallast`)

**Interfaces:**
- Consumes: `out/mem_ballast --lock <GB>` (Task 2).
- Produces: `SMALL_MAC=8` and `OUTPUT=WxH` environment variables for `tools/m5_pass.sh`; `out/perf/<name>.wired` (one `epoch pages` line per 5 s) and a printed `Wired peak: N.NN GB` line after the stall report. Tasks 4-7 use them.

- [ ] **Step 1: Write the failing tests** (add to class `M5PassBallast`)

```python
    def run_pass(self, **extra):
        env = dict(os.environ, **extra)
        env.pop('BB_GAME_DIR', None)
        return subprocess.run(['/bin/bash', str(ROOT / 'tools' / 'm5_pass.sh'), 'x', 'route'],
                              capture_output=True, text=True, env=env)

    def test_rejects_an_unsupported_small_mac(self):
        r = self.run_pass(SMALL_MAC='4')
        self.assertEqual(r.returncode, 2)
        self.assertIn("bad SMALL_MAC '4' (only 8 is supported)", r.stderr)

    def test_rejects_a_bad_output(self):
        r = self.run_pass(OUTPUT='720p')
        self.assertEqual(r.returncode, 2)
        self.assertIn("bad OUTPUT '720p' (WIDTHxHEIGHT)", r.stderr)

    def test_small_mac_needs_the_wired_limit(self):
        limit = subprocess.run(['sysctl', '-n', 'iogpu.wired_limit_mb'], capture_output=True,
                               text=True).stdout.strip()
        if limit == '5461':
            self.skipTest('the wired limit is already set for the simulation')
        r = self.run_pass(SMALL_MAC='8')
        self.assertEqual(r.returncode, 2)
        self.assertIn('sudo sysctl iogpu.wired_limit_mb=5461', r.stderr)
```

- [ ] **Step 2: Run them to see them fail**

```bash
PYTHONPATH=tests python3 -m unittest test_mem_ballast.M5PassBallast -v
```

Expected: the three new tests FAIL (the script stops at the `BB_GAME_DIR` check with exit 1).

- [ ] **Step 3: Implement** — in `tools/m5_pass.sh`:

Header comment, after the `BALLAST_GB` paragraph, add:

```bash
# SMALL_MAC=8 (environment): an 8 GB Mac on a larger one (docs/superpowers/plans/2026-12-08-8gb-mac-memory.md):
#        out/mem_ballast --lock holds hw.memsize - 8 GiB wired, the game gets 4 GiB Metal buffers
#        (BB_MAX_BUFFER_GIB=4) and an 8 GB Mac's texture marks (BB_GC_BUDGET_MB=5461). Needs
#        `sudo sysctl iogpu.wired_limit_mb=5461` first (=0 restores it; a reboot does too).
# OUTPUT=WxH (environment): output resolution written to the ini (default 1920x1080).
# Every pass samples the Mac's wired memory (vm_stat) every 5 s into out/perf/<name>.wired.
```

Right after the `BALLAST_GB` validation block (before `: "${BB_GAME_DIR:?…}"`), add:

```bash
small=${SMALL_MAC:-}
if [[ -n $small && $small != 8 ]]; then
    echo "bad SMALL_MAC '$small' (only 8 is supported)" >&2
    exit 2
fi
output=${OUTPUT:-1920x1080}
if [[ ! $output =~ ^[0-9]+x[0-9]+$ ]]; then
    echo "bad OUTPUT '$output' (WIDTHxHEIGHT)" >&2
    exit 2
fi
small_wired_mb=5461
lock_gb=0
small_env=()
if [[ -n $small ]]; then
    have=$(sysctl -n iogpu.wired_limit_mb)
    if [[ $have != "$small_wired_mb" ]]; then
        echo "SMALL_MAC=8 needs an 8 GB Mac's Metal wired limit: sudo sysctl iogpu.wired_limit_mb=$small_wired_mb (now $have; =0 restores it)" >&2
        exit 2
    fi
    lock_gb=$(( ($(sysctl -n hw.memsize) >> 30) - 8 ))
    small_env=(BB_MAX_BUFFER_GIB=4 "BB_GC_BUDGET_MB=$small_wired_mb")
fi
```

In the ini heredoc, replace the two resolution lines with:

```bash
output_res=$output
standard_output_res=$output
```

Replace the whole ballast block (from `ballast_pid=` through the closing `fi` after `echo "Ballast: $ballast GB"`) with:

```bash
helper_pids=()
cleanup() {
    for p in ${helper_pids[@]+"${helper_pids[@]}"}; do kill "$p" 2>/dev/null || true; done
}
trap cleanup EXIT
start_ballast() { # <label> <mem_ballast arguments...>
    local label=$1 pid
    shift
    if [[ ! -x out/mem_ballast ]]; then
        echo "out/mem_ballast missing: run bash build_macos.sh" >&2
        exit 2
    fi
    out/mem_ballast "$@" > "$P/$name.$label" &
    pid=$!
    helper_pids+=("$pid")
    for _ in $(seq 240); do
        grep -q '^ready ' "$P/$name.$label" && return 0
        if ! kill -0 "$pid" 2>/dev/null; then
            echo "mem_ballast ($label) exited before it was ready" >&2
            exit 1
        fi
        sleep 0.5
    done
    echo "mem_ballast ($label) not ready after 120 s" >&2
    exit 1
}
if awk -v gb="$ballast" 'BEGIN { exit !(gb > 0) }'; then
    start_ballast ballast "$ballast"
    echo "Ballast: $ballast GB"
fi
if (( lock_gb > 0 )); then
    start_ballast locked --lock "$lock_gb"
    echo "Small Mac: 8 GB ($lock_gb GB locked, Metal wired limit $small_wired_mb MB, 4 GiB buffers)"
fi
(
    while :; do
        vm_stat | awk -v t="$(date +%s)" '/Pages wired down/ { gsub(/\./, "", $4); print t, $4 }'
        sleep 5
    done
) > "$P/$name.wired" &
helper_pids+=("$!")
```

In the `env … bash run.sh` line, add the small-Mac variables before `"$@"`:

```bash
    "${mode[@]}" ${small_env[@]+"${small_env[@]}"} "$@" bash run.sh > "$P/$name.log" 2>&1 || status=$?
```

Replace the old ballast stop block (`if [[ -n $ballast_pid ]]; then … fi`) with:

```bash
cleanup
wait 2>/dev/null || true
```

After `python3 tools/stall_report.py "$P/$name.log"`, add:

```bash
awk -v page="$(pagesize)" '$2 > max { max = $2 } END { if (NR) printf "Wired peak: %.2f GB\n", max * page / 1073741824 }' "$P/$name.wired"
```

- [ ] **Step 4: Run the tests and syntax check**

```bash
bash -n tools/m5_pass.sh
PYTHONPATH=tests python3 -m unittest test_mem_ballast -v
```

Expected: no syntax error; all PASS (the wired-limit test is skipped only if the limit is already 5461).

- [ ] **Step 5: Commit**

```bash
git add tools/m5_pass.sh tests/test_mem_ballast.py
git commit -m "m5_pass.sh: SMALL_MAC=8 simulates an 8 GB Mac, OUTPUT sets the resolution, wired memory sampled"
```

---

### Task 4: Baseline on the simulated 8 GB Mac (measurement, no code)

**Interfaces:**
- Consumes: `SMALL_MAC=8`, `OUTPUT`, `.wired` (Task 3).
- Produces: the baseline table in FINDINGS that Tasks 5-7 compare against, and the go/no-go for them.

- [ ] **Step 1: The user sets the wired limit** (ask in chat; it is their system setting)

```bash
sudo sysctl iogpu.wired_limit_mb=5461
```

- [ ] **Step 2: Build what the passes run**

```bash
bash build_macos.sh
```

Expected: ends with `Built …/out/bbgpu-host` and no error.

- [ ] **Step 3: Four passes, ~90 s apart, A/B/A/B**

```bash
BB_GAME_DIR=<game> OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh ref720-1 route
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-base-1 route
BB_GAME_DIR=<game> OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh ref720-2 route
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-base-2 route
```

Expected per pass: `Benchmark: done`, a stall report with a Memory summary, a `Wired peak` line. For each `s8-*` log also record:

```bash
grep -E 'GPU arena: layout|GPU memory at start|GPU runs: [0-9]|Memory pressure reaction' out/perf/s8-base-1.log
```

- [ ] **Step 4: Record in `docs/FINDINGS.md`** a section `## 2026-MM-DD: the simulated 8 GB Mac (plan 2026-12-08-8gb-mac-memory, Task 4)` with the method (Global Constraints' simulation values), one table row per pass (FPS median, lowest, windows < 57, < 50, swap peak, compressor peak, decompression median, images peak, buffers, host footprint peak, wired peak) and the GPU run sizes.

- [ ] **Step 5: Decide**

- Both `s8-base` passes meet the simulation targets (Pass targets): skip Tasks 5-7, go to Task 8.
- The game stops (`Crash:` or `STOP:` in the log): stop and debug that first (superpowers:systematic-debugging); the plan resumes after the fix.
- Otherwise: Tasks 5-7 in order.

- [ ] **Step 6: Commit**

```bash
git add docs/FINDINGS.md
git commit -m "FINDINGS: baseline on a simulated 8 GB Mac"
```

---

### Task 5: Image cap on 8 GB Macs

On an 8 GB Mac the marks already sit on the 2 GiB floor (working set 5461 MiB − 3530 MiB of buffers < 2 GiB), so images may take 2 GiB before collecting: more than the Mac can spare. The cap exists (`BB_IMAGE_BUDGET_MB`), unused by default.

**Files:**
- Modify: `gpu/shim/bbport_image_budget.h:18-23`
- Test: `tests/test_image_budget.cpp:65-68`

**Interfaces:**
- Produces: `BbImageBudget::DefaultCap(physical)` returns `SmallMacCap` for `physical <= 8 * GiB`, else 0. `constexpr std::uint64_t SmallMacCap` (bytes), set from Step 1.

- [ ] **Step 1: A/B the cap on the simulation** (~90 s apart; each candidate twice, between baseline passes)

```bash
for cap in 1024 1536; do
  BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-cap$cap-1 route BB_IMAGE_BUDGET_MB=$cap
  BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-base-3 route
  BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-cap$cap-2 route BB_IMAGE_BUDGET_MB=$cap
done
```

Pick the candidate with the lower swap peak whose FPS median does not fall below the baseline's and whose `images evicted` count does not grow every window (constant eviction re-uploads textures: stutter). If neither improves on the baseline, stop this task: record the passes in FINDINGS and go to Task 6. Write the pick into Step 3 as `SmallMacCap` (1024 MiB is shown below).

- [ ] **Step 2: Write the failing test** — in `tests/test_image_budget.cpp`, replace the block `// No default cap yet, on any Mac.` and its loop with:

```cpp
    // 8 GB Macs get an image cap (plan 2026-12-08-8gb-mac-memory, Task 5); larger Macs none.
    CHECK(DefaultCap(8 * GiB) == SmallMacCap);
    for (std::uint64_t gb : {16, 24, 32, 48}) {
        CHECK(DefaultCap(gb * GiB) == 0);
    }
    // An 8 GB Mac: working set 5461 MiB, the runs charged as they are (3530 MiB): the 2 GiB
    // floor, then the cap.
    Inputs mac8;
    mac8.working_set = 5461 * MiB;
    mac8.charged = 3530 * MiB;
    mac8.physical = 8 * GiB;
    m = Compute(mac8);
    CHECK(m.cap == SmallMacCap && m.base == SmallMacCap);
    CHECK(m.collect == SmallMacCap / 100 * 70);
    // BB_IMAGE_BUDGET_MB=0 still removes it.
    mac8.cap_override = NoCap;
    CHECK(Compute(mac8).cap == 0 && Compute(mac8).base == 2 * GiB);
```

- [ ] **Step 3: Run it to see it fail**

```bash
/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test && out/image-budget-test
```

Expected: compile error, `SmallMacCap` undeclared.

- [ ] **Step 4: Implement** — in `gpu/shim/bbport_image_budget.h`, replace `DefaultCap` and its comment with:

```cpp
/// The image cap on 8 GB Macs (plan 2026-12-08-8gb-mac-memory, Task 5: picked by the A/B on a
/// simulated 8 GB Mac; FINDINGS). Their marks sit on the 2 GiB floor, more than they can spare.
constexpr std::uint64_t SmallMacCap = 1024 * MiB;

/// The image cap on a Mac with `physical` bytes of memory, 0 = none. Only 8 GB Macs get one: on
/// 16 GB the A/B (plan 2026-12-08-m5-memory-footprint, Task 8) did not pick one.
constexpr std::uint64_t DefaultCap(std::uint64_t physical) {
    return physical != 0 && physical <= 8 * GiB ? SmallMacCap : 0;
}
```

- [ ] **Step 5: Run the test**

```bash
/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test && out/image-budget-test
```

Expected: exit 0, no `CHECK failed` line.

- [ ] **Step 6: Record and commit** — add the Step 1 passes to the FINDINGS section of Task 4, then:

```bash
git add gpu/shim/bbport_image_budget.h tests/test_image_budget.cpp docs/FINDINGS.md
git commit -m "Image cap on 8 GB Macs (A/B on the simulated 8 GB Mac)"
```

---

### Task 6: Memory-pressure reaction on by default on 8 GB Macs

**Files:**
- Modify: `gpu/shim/bbport_memory_pressure.h:14-16`, `gpu/shim/bbport_memory_pressure.cpp:27-28`
- Test: `tests/test_image_budget.cpp` (it already includes the header)

**Interfaces:**
- Consumes: `BbMemoryPressure::StartLevel(env, default_on)` (exists).
- Produces: `constexpr bool BbMemoryPressure::DefaultOn(std::uint64_t physical)`; `Start()` uses it with `hw.memsize`.

- [ ] **Step 1: A/B on the simulation** (with Task 5's cap if it was kept; `BB_MEMORY_PRESSURE=1` forces the reaction on)

```bash
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-mp-1 route BB_MEMORY_PRESSURE=1
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-base-4 route
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-mp-2 route BB_MEMORY_PRESSURE=1
```

Keep it if both `s8-mp` passes have a lower swap peak or fewer windows under 50 than `s8-base-4` without a lower FPS median. Otherwise record the passes and skip to Task 7.

- [ ] **Step 2: Write the failing test** — append before the final `return` in `tests/test_image_budget.cpp`:

```cpp
    // The pressure reaction is on by default on 8 GB Macs only; BB_MEMORY_PRESSURE still decides.
    CHECK(BbMemoryPressure::DefaultOn(8 * GiB));
    CHECK(!BbMemoryPressure::DefaultOn(16 * GiB));
    CHECK(!BbMemoryPressure::DefaultOn(0));
    CHECK(BbMemoryPressure::StartLevel(nullptr, BbMemoryPressure::DefaultOn(8 * GiB)) == 0);
    CHECK(BbMemoryPressure::StartLevel("0", BbMemoryPressure::DefaultOn(8 * GiB)) == -1);
    CHECK(BbMemoryPressure::StartLevel(nullptr, BbMemoryPressure::DefaultOn(16 * GiB)) == -1);
```

- [ ] **Step 3: Run it to see it fail**

```bash
/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test && out/image-budget-test
```

Expected: compile error, `DefaultOn` is not a member of `BbMemoryPressure`.

- [ ] **Step 4: Implement**

In `gpu/shim/bbport_memory_pressure.h`, add `#include <cstdint>` after `#include <cstring>`, and after `kDefaultOn`:

```cpp
/// On by default on 8 GB Macs (plan 2026-12-08-8gb-mac-memory, Task 6), off on larger ones.
constexpr bool DefaultOn(std::uint64_t physical) {
    return kDefaultOn || (physical != 0 && physical <= (std::uint64_t{8} << 30));
}
```

In `gpu/shim/bbport_memory_pressure.cpp`, add `#include <sys/sysctl.h>` and `#include <cstdint>`, and replace the `StartLevel` call in `Start()` with:

```cpp
        std::uint64_t physical = 0;
        size_t size = sizeof physical;
        if (sysctlbyname("hw.memsize", &physical, &size, nullptr, 0) != 0) {
            physical = 0;
        }
        const int start = StartLevel(std::getenv("BB_MEMORY_PRESSURE"), DefaultOn(physical));
```

- [ ] **Step 5: Run the test and build the GPU library**

```bash
/usr/bin/clang++ -std=c++20 -O1 -Wall -Wextra -Werror -Igpu/shim tests/test_image_budget.cpp -o out/image-budget-test && out/image-budget-test
ninja -C out/gpu-arm64 bbgpu
```

Expected: test exit 0; the library builds.

- [ ] **Step 6: Record and commit**

```bash
git add gpu/shim/bbport_memory_pressure.h gpu/shim/bbport_memory_pressure.cpp tests/test_image_budget.cpp docs/FINDINGS.md
git commit -m "Memory-pressure reaction on by default on 8 GB Macs (A/B on the simulated 8 GB Mac)"
```

---

### Task 7: Spike: guest buffers out of the residency set

The runs (~3.4 GB with guards) are added to Metal's residency set, which wires them for as long as they exist (FINDINGS 2026-10-26, #69): on an 8 GB Mac that is 40% of the memory, never compressed or swapped. Without direct memory access no shader reads guest memory by address, so the buffers may only need residency while a command buffer uses them. This may fault (bindings through argument buffers need residency); `MonitorLayout` then writes the layout fallback. Keep it only if it holds.

**Files:**
- Modify: `gpu/shadps4/video_core/buffer_cache/buffer_cache.cpp` (`SetUpChunk`)

**Interfaces:**
- Produces: `BB_ARENA_RESIDENT=0` (span/runs without direct memory access): guest memory buffers are neither added to the residency set nor declared on encoders.

- [ ] **Step 1: Implement the switch** — in `SetUpChunk`, replace `device.MakeResident(buffer->Handle());` and the `declare` lambda's condition with:

```cpp
    // BB_ARENA_RESIDENT=0 (plan 2026-12-08-8gb-mac-memory, Task 7): span/runs buffers stay out of
    // the residency set (it wires them for good) when no shader reads guest memory by address;
    // Metal makes a buffer resident while a command buffer binds it. A spike: GPU page faults
    // here step the layout back (MonitorLayout).
    static const bool resident = [] {
        const char* env = std::getenv("BB_ARENA_RESIDENT");
        const bool on = !env || env[0] != '0';
        if (!on) {
            std::printf("GPU arena: guest memory buffers outside the residency set "
                        "(BB_ARENA_RESIDENT=0)\n");
        }
        return on;
    }();
    const bool keep_resident = resident || layout == Layout::Legacy || bda_pagetable_buffer;
    if (keep_resident) {
        device.MakeResident(buffer->Handle());
    }
    static const bool declare = [] {
        const char* env = std::getenv("BB_ARENA_DECLARE");
        const bool on = !env || env[0] != '0';
        if (!on) {
            std::printf("GPU arena: not declared on encoders (BB_ARENA_DECLARE=0)\n");
        }
        return on;
    }();
    if (declare && keep_resident) {
```

(the body of that `if`, `scheduler.Record(...)`, stays as it is).

- [ ] **Step 2: Unit check: the runs layout still works without residency**

```bash
ninja -C out/gpu-arm64 arena-layout-test
for m in "" 8gb split; do BB_ARENA_RESIDENT=0 BB_GPU_USER_DIR=/tmp/bb-gpu-user out/gpu-arm64/arena-layout-test $m | tail -1; done
```

Expected: `0 failures` three times (blits make their buffers resident). If not, stop the spike: revert the change, record why in MACOS_BACKLOG, go to Task 8.

- [ ] **Step 3: Game passes** (build first: `bash build_macos.sh`; ~90 s apart)

```bash
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-nores-1 route BB_ARENA_RESIDENT=0
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-base-5 route
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-nores-2 route BB_ARENA_RESIDENT=0
grep -E 'GPU page faults|next launch uses the previous layout|Crash:' out/perf/s8-nores-*.log
```

Keep it only if: no fallback line and no crash in either pass, `Benchmark: done`, wired peak lower than `s8-base-5`'s, and FPS median not lower. (Each pass gets a fresh data folder, so a fallback cannot leak between passes.)

- [ ] **Step 4a (kept): make it the 8 GB default** — change the lambda's default to off on 8 GB Macs:

```cpp
    static const bool resident = [] {
        const char* env = std::getenv("BB_ARENA_RESIDENT");
        std::uint64_t physical = 0;
        size_t size = sizeof physical;
        if (sysctlbyname("hw.memsize", &physical, &size, nullptr, 0) != 0) {
            physical = 0;
        }
        const bool small = physical != 0 && physical <= (std::uint64_t{8} << 30);
        const bool on = env ? env[0] != '0' : !small;
        if (!on) {
            std::printf("GPU arena: guest memory buffers outside the residency set (%s)\n",
                        env ? "BB_ARENA_RESIDENT=0" : "an 8 GB Mac");
        }
        return on;
    }();
```

Run Step 2's command again without `BB_ARENA_RESIDENT` (expected `0 failures` three times), then:

```bash
git add gpu/shadps4/video_core/buffer_cache/buffer_cache.cpp docs/FINDINGS.md
git commit -m "8 GB Macs: guest memory buffers outside the residency set (A/B on the simulated 8 GB Mac)"
```

- [ ] **Step 4b (dropped): keep the switch, default unchanged** — record the passes and the reason in FINDINGS and a MACOS_BACKLOG line, then:

```bash
git add gpu/shadps4/video_core/buffer_cache/buffer_cache.cpp docs/FINDINGS.md docs/MACOS_BACKLOG.md
git commit -m "BB_ARENA_RESIDENT=0: guest buffers outside the residency set (spike, off)"
```

---

### Task 8: Re-measure the simulated 8 GB Mac with the kept defaults (measurement)

- [ ] **Step 1: Build and run two passes with the kept changes** (their defaults key on `hw.memsize`, which the simulation does not change, so pass each kept switch explicitly: `BB_IMAGE_BUDGET_MB=<SmallMacCap in MiB>` if Task 5 kept it, `BB_MEMORY_PRESSURE=1` if Task 6 kept it, `BB_ARENA_RESIDENT=0` if Task 7 kept it)

```bash
bash build_macos.sh
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-final-1 route <kept switches>
BB_GAME_DIR=<game> SMALL_MAC=8 OUTPUT=1280x720 PRESET=3 tools/m5_pass.sh s8-final-2 route <kept switches>
```

- [ ] **Step 2: Record** in the FINDINGS section, against the Pass targets. Then the user restores the wired limit:

```bash
sudo sysctl iogpu.wired_limit_mb=0
```

- [ ] **Step 3: Commit**

```bash
git add docs/FINDINGS.md
git commit -m "FINDINGS: simulated 8 GB Mac with the 8 GB defaults"
```

---

### Task 9: Play test on the real M1 8 GB (needs the user's yes to publish a test build)

**Interfaces:**
- Consumes: the branch as of Task 8.
- Produces: the M1 session log and its stall report; the inputs to Task 10.

- [ ] **Step 1: Ask the user** whether to publish a test build (a GitHub pre-release, not Latest) on `AngeloResplandes/bbmac`, and under which version (plain numbers, e.g. `0.5.17.3`; a `-test` suffix keeps it out of the normal update channel). Nothing below runs without that yes.

- [ ] **Step 2 (after the yes): tag and run the release workflow** (a pushed tag does not start it on this repo)

```bash
git push origin small-mac-8gb
git tag mac-v0.5.17.3-test1 small-mac-8gb
git push origin mac-v0.5.17.3-test1
gh workflow run macos-release.yml -R AngeloResplandes/bbmac --ref mac-v0.5.17.3-test1
gh run list -R AngeloResplandes/bbmac --workflow macos-release.yml --limit 1
```

Expected: a run in progress (~30 min), then a pre-release titled `mac-v0.5.17.3-test1`. Leave it a pre-release.

- [ ] **Step 3: Give the M1 owner this checklist** (in Portuguese in chat):

1. Install the test build; in the launcher: output 1280×720, MetalFX, Performance, 30 FPS cap, texture compression on, windowed. Quit the browser and other apps.
2. Load a save in Central Yharnam (or the route's area) and play 15 minutes: run through, fight, use a lamp once.
3. Then 10 minutes at the 60 FPS cap, same area.
4. Send `~/Library/Logs/Bloodborne/game.log` (the session log), plus `game.previous.log` if they restarted, and a screenshot of Activity Monitor's Memory tab (Memory Pressure graph) taken at the end.
5. On a crash: the crash bundle from `~/Library/Logs/Bloodborne/Reports`.

- [ ] **Step 4: Analyse the logs**

```bash
python3 tools/stall_report.py <path>/game.log
grep -E 'GPU arena|GPU memory at start|GPU runs: [0-9]|Memory pressure reaction|Crash:|STOP:' <path>/game.log
```

Compare with the real-M1 Pass targets. Replace 5461 with the logged "Metal working set" in Global Constraints if it differs, and note it.

- [ ] **Step 5: Record and commit**

```bash
git add docs/FINDINGS.md
git commit -m "FINDINGS: play test on a MacBook Air M1 8 GB"
```

If the real targets are missed, stop here: write what the logs show (swap, images, buffers, FPS by minute) to FINDINGS and MACOS_BACKLOG, and bring it to the user before any further change.

---

### Task 10: The launcher's 8 GB advice and docs

**Files:**
- Modify: `launcher/Model/Recommendation.swift:110-118`, `launcher/Tests/main.swift:1151`, `README.md`, `docs/MACOS_BACKLOG.md`

**Interfaces:**
- Consumes: Task 9's outcome (targets met at the 30 cap; whether 60 held).

- [ ] **Step 1: Write the failing test** — in `launcher/Tests/main.swift`, replace the 8 GB note check with:

```swift
    check(Recommendation.memoryNote(memoryGB: 8)?.contains("720p") == true
          && Recommendation.memoryNote(memoryGB: 8)?.contains("untested") == false, "8 GB note")
```

- [ ] **Step 2: Run the launcher tests to see it fail**

```bash
bash scripts/macos/build_launcher.sh --test
```

Expected: `FAIL: 8 GB note`.

- [ ] **Step 3: Implement** — in `Recommendation.memoryNote`, replace the 8 GB string with (when Task 9 met the targets at the 30 cap):

```swift
            return "On Macs with 8 GB of memory: 720p or lower with MetalFX, the 30 FPS cap, and other apps closed (tested on a MacBook Air M1 8 GB)."
```

- [ ] **Step 4: Run the launcher tests**

```bash
bash scripts/macos/build_launcher.sh --test
```

Expected: all checks pass.

- [ ] **Step 5: Docs** — README: one line in the requirements/known-limits section stating the 8 GB advice and the tested Mac; MACOS_BACKLOG: close the 8 GB entry (or leave what Task 9 left open, e.g. 60 FPS on 8 GB).

- [ ] **Step 6: Commit**

```bash
git add launcher/Model/Recommendation.swift launcher/Tests/main.swift README.md docs/MACOS_BACKLOG.md
git commit -m "Launcher: 8 GB Mac advice from the M1 play test"
```

- [ ] **Step 7: Integration** — ask the user how to integrate `small-mac-8gb` (merge into master, a full release); superpowers:finishing-a-development-branch.
