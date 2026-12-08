# Memory footprint on 16 GB Macs: design

Status: approved design (2026-12-08), branch `perf-m5-stalls`.
Follows `2026-12-07-m5-stall-optimization-design.md`, whose measurements found the real cause.

## Problem

On the user's base M5 MacBook Air (16 GB, 4 P + 6 E cores, macOS 27.2.1), at 1920 × 1080 MetalFX
Performance with a 60 cap, the scripted Central Yharnam route dips to 40-50 FPS when a browser is
open and holds 60 when other apps are closed (docs/FINDINGS.md, 2026-12-08):

| run | FPS median | windows < 57 | spikes | kernel decompression |
|---|---|---|---|---|
| Brave + Claude open (6 passes) | 41.4-56.0 | 16-26 of 32-39 | 503-596 | ~100 MB/s |
| Brave closed, pass 1 | 59.9 | 3 of 29 | 209 | 35 MB/s |
| Brave closed, pass 2 | 59.8 | 8 of 30 | 271 | 23 MB/s |

During a route pass with the browser open, free memory sits at ~130 MB, the compressor holds
~4.4 GB, and swap grows from pass to pass. The game process (bb-probe) has a 3.2 GB footprint
(3.1 GB "Untagged" = guest memory the game wrote) with ~0.5 GB resident; the GPU host
(bbgpu-host) has 4.9 GB with ~1.0 GB resident: `__GUESTRSV` 1.7 GB (its view of guest memory),
owned unmapped graphics 1.27 GB, IOAccelerator 0.84 GB, Malloc Large 0.7 GB, Malloc Small 0.15 GB.
The texture cache's marks are computed from Metal's recommended working set (12,124 MiB here):
collect / pressure / critical at 3,822 / 4,368 / 4,805 MiB, so no image is evicted below 3.8 GB
whatever the rest of the Mac needs.

Relayed GPU faults (F1) and thread QoS were measured and don't move FPS (FINDINGS 2026-12-07).

## Goal

With a browser and the Claude app open on the 16 GB M5:

- the route at 1080p MetalFX Performance, 60 cap: FPS median ≥ 58 and at most 5 Frame stats
  windows under 57, measured with a 5 GB memory ballast (below; 3 GB did not reproduce the
  browser case, FINDINGS 2026-12-08 Milestone 0);
- a ~30-minute play session of the user's with the browser open holds the same.

Owner's choices (2026-12-08): the browser + Claude case is the target; reduced textures are
acceptable if the identical-image steps are not enough (approach A: measure, then cut in steps).

## Rules

- Each change sits behind an environment variable or a setting, and becomes the default only if
  the route with the ballast improves in two passes, each between reference passes, without the
  route without ballast getting worse. Screenshots at the same spots must not change, except for
  step 4, which changes textures by the owner's choice and needs the owner's visual check.
- Results go to docs/FINDINGS.md. Scratch `BB_DATA_DIR` only; no lldb on the Rosetta process; no
  signals to guest threads; no builds while the game runs; nothing pushed or merged unasked.
- Stop as soon as the goal is met.

## Part 0: a reproducible load and the accounting

**`tools/mem_ballast`** (C, built by `build_macos.sh`, arm64): `mem_ballast <GB>` allocates the
given size, writes every page, then rewrites a rotating slice every second so the pages stay
active, like a browser's. It exits on SIGTERM or when its parent dies. `tools/m5_pass.sh` gains
`BALLAST_GB=N`: it starts the ballast before the game, waits for it to report "ready", and stops
it after the pass. All comparisons are done with the reference ballast (`BALLAST_GB=5`, from the
baseline) and without.

**Memory line.** With `BB_FRAME_STATS=1`, the GPU host prints one line per 5 s Frame stats window:

```
Memory: Mac free 0.13 GB, compressor 4.4 GB, swap 2.5 GB, decompressed 85 MB/s; game 3.2 GB (0.5 resident); host 4.9 GB (1.0 resident): images 1.27 GB, buffers 0.84 GB, malloc 0.85 GB, guest view 1.7 GB (1.7 shared); images evicted 12, written back 3
```

- Mac: `host_statistics64(HOST_VM_INFO64)` (free, compressor pages, decompressions since the last
  line) and `sysctl vm.swapusage`.
- host: `task_info(TASK_VM_INFO)` `phys_footprint` and `resident_size`; game: through the game's
  pid from the shared block, with `proc_pid_rusage(RUSAGE_INFO_V4)` (`task_for_pid` is refused
  for a process that is not the host's child).
- images: the collector's usage (`BbStats::gc_used_bytes`: Metal allocated minus resident
  buffers, what the marks compare); buffers: the resident buffers (`BbStats::gc_resident_bytes`);
  malloc: `malloc_zone_statistics(NULL)` `size_in_use`; guest view: the host's resident bytes in
  the guest range (`mach_vm_region` walk, once per 5 s), and the part in shared regions.
- images evicted and written back since the previous line (the collector's counts).

`tools/stall_report.py` summarizes the Memory lines (first, peak and last of each item) and
prints the FPS of the windows with the most and the least decompression, so the link between
paging and slow windows shows in one report.

**Shared or copied guest memory.** The host maps guest memory from the game's Mach named entry
(`runtime_memory_pool_entry()`), which should share pages. Check: the `share_mode` of the host's
guest-range regions (a named entry reads `SM_TRUESHARED`; checked on this Mac on arm64 and under
Rosetta), printed as the guest view's shared part. If at least 90% of the guest view is shared,
`__GUESTRSV` is counted twice by `footprint`; if not, there is a second copy, and removing it
becomes the first cut.

**Baseline:** route ×2 without ballast, ×2 with `BALLAST_GB=3`, bracketed (ballast off, on, on,
off), plus the user's 30-minute session with the browser open and the memory line on.

## Part 1: image budget from physical memory

In `texture_cache.cpp` the budget becomes, on Macs with 24 GB of memory or less,

```
budget = min(budget as today, image cap)
```

where the image cap is a function of physical memory (`hw.memsize`). Its default for 16 GB comes
from Part 0: the image bytes the route and the 30-minute session need, plus a margin; A/B of
2 / 2.5 / 3 GB with `BB_IMAGE_BUDGET_MB=<MB>` (which sets the cap on any Mac; 0: none). The
collector's usage was ~2.0 GB on the route and 2.5 GB after 12 minutes of play, so 1.5 GB would
evict constantly. The marks keep
their percentages (collect 70%, pressure and critical as today). The function that turns physical
memory, the working set and the charged buffers into marks moves into a small pure function with
unit tests.

The collector already evicts only images unused for several frames. A GPU-written image must be
copied back to guest memory before eviction, which is costly, so the Memory line counts
evictions and write-backs per window. A cap that makes the cache evict and reload the same images
(write-backs every window in the route) is too small.

**Memory-pressure reaction** (GPU host): a `DISPATCH_SOURCE_TYPE_MEMORYPRESSURE` source.

- warning: the collect mark drops to 75% of the current image bytes (the other marks keep their
  distance above it), never below half the image cap, and a collection runs at the next
  submission;
- critical: the same with 50% of the current image bytes, plus
  `malloc_zone_pressure_relief(NULL, 0)`;
- normal: the marks return to the computed ones.

`BB_MEMORY_PRESSURE=0` turns the reaction off and `=1` on (off by default until the A/B, per the
rules); `=warn` / `=critical` start at that level, to test the reaction. Each event is logged once
with what it freed.

## Part 2: what else the GPU host holds

- **Malloc Large 0.7 GB**: find the owners with `heap -s` / `vmmap --summary` on bbgpu-host (an
  arm64 process: no debugger is attached to the Rosetta process) and with
  `MallocStackLogging=lite` in a scratch pass.
- **IOAccelerator 0.84 GB**: separate the buffers that wrap guest memory (no extra memory if the
  pages are shared) from upload, staging and readback buffers, from the buffer cache's own
  counters.
- Each owner found gets a fix only if it is real waste (a buffer that only grows, a copy kept
  after use, a cache held whole in memory), behind a switch, under the same A/B rule. If nothing
  large shows up, this part ends with its report in FINDINGS.

## Part 3: reduced texture memory (only if Parts 1-2 are not enough)

`texture_memory=full|reduced` in bbport.ini (launcher: Settings, "Texture memory"). Reduced: sampled
images uploaded from guest memory whose largest side is 1024 or more are created without their
largest mip level (half size, about 75% less memory); render targets, storage images and any image
the GPU writes stay as they are. The recommended-settings model picks `reduced` on Macs with 16 GB
or less.

This starts with a feasibility spike: the image info, its views and the LOD the game's shaders ask
for (including size queries) must stay consistent when level 0 is missing. If the spike shows
visual errors with no simple fix, the step stops and is recorded in FINDINGS. Before becoming the
16 GB default, the owner checks screenshots at the same spots.

## Milestones

Each ends with a test package (`0.5.17-mem<N>`) and a ~30-minute session of the user's with the
browser open, read with `tools/stall_report.py`.

0. Ballast, memory line, report summary, baseline, shared-or-copy check.
1. Image cap and the memory-pressure reaction, with A/B.
2. GPU host leftovers.
3. Reduced texture memory (spike, then implementation and the owner's check).

## Testing

- Unit tests: the marks function (physical memory, working set, charged buffers → marks;
  16 / 24 / 32 GB and `BB_IMAGE_BUDGET_MB`), the Memory line parser in `tests/test_stall_report.py`,
  `mem_ballast` (allocates, stays near its size, exits with its parent).
- Route passes with and without the ballast, bracketed, as above; the user's sessions.

## Risks

- Eviction churn: a cap too small reloads images on area changes. Watched by evictions and
  write-backs per window.
- Reduced textures change the picture: an option, and the owner's check before it is a default.
- The ballast is not a browser: the user's sessions with a real browser are each milestone's proof.

## Out of scope

The guest memory the game writes itself (3.1 GB in bb-probe): it belongs to the game and only
shrinks if the game uses less.
