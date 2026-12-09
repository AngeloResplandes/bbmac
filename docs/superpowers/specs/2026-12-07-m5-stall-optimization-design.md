# Steady 60 on a base M5: stall optimization design

Status: approved in brainstorming 2026-12-07, branch `perf-m5-stalls` (from `recommended-settings`).

## Problem

On the user's MacBook Air (Mac17,3, Apple M5, 4 performance + 6 efficiency cores, 8-core GPU, 16 GB,
macOS 27.2) the game dips to 40-50 FPS at the recommended profile (1920 × 1080, MetalFX
Performance, 60 cap), as it did at MetalFX Quality. Lowering the render resolution did not remove
the dips, so they are not mainly GPU time.

Evidence (10.4 minutes of play with `BB_FRAME_STATS=1`, MetalFX Quality, 2026-12-07,
`out/macdata-calib/results/play.log`; classification by the spike lines' breakdown):

| Cause of the slow frame | Slow frames (of 1,661) |
|---|---|
| Game thread waited > 3 ms on GPU page faults | 1,094 (1,385 with any wait > 3 ms) |
| Present thread waited 8-17 ms for a drawable (GPU behind or 2 drawables) | 338 |
| Other waits | 103 |
| Game main thread busy (CPU) | 76 |
| GPU frames-ahead wait | 20 |
| Shader compile wait | 16 |
| `Core.Res.PostProcessor` busy | 14 |

- Fault waits in slow frames: median 5.8 ms (p90 15.9 ms) over ~28 faults, about 32% of the slow
  frame; ~200 µs a fault against the ~25 µs the split design expected
  (docs/DESIGN_NATIVE_GPU_PROCESS.md). Write faults: ~700/s in play (p90 844).
- GPU at the stand (FINDINGS 2026-12-07): MetalFX Quality 10.9 ms, Performance 8.9 ms, of which
  ~5 ms does not depend on resolution.
- Area entries create 400-700 textures in one frame (130-230 MB): 100-300 ms frames
  (MACOS_BACKLOG, M3 Pro 2026-10-20).

## Goal

On the user's M5 Air, at 1920 × 1080, MetalFX Performance, 60 FPS cap:

- no 5-second Frame stats window under ~57 FPS in normal play;
- far fewer frames over 50 ms (area entries under 50 ms instead of 100-300 ms).

Image quality headroom (back to MetalFX Quality) is a later goal, not this one.

## Rules for every change

- Behind an environment variable; on by default only if the stall report or GPU ms improves on
  the user's Mac with the same scene, and screenshots at the same spots do not change.
- Measured before and after: the scripted city route at 60 (`benchmark/route.pad`), the stand on
  the save copy (`out/macdata-calib`, `BB_BENCH_MIN_DRAWS=300`), and, at each milestone, ~10 minutes
  of the user's own play with `BB_FRAME_STATS=1` where the dips happen.
- Results in docs/FINDINGS.md. Nothing pushed or merged without the user asking.
- Safety: test runs only with a scratch `BB_DATA_DIR` (never the real saves); never attach lldb or
  debugserver to the Rosetta process; never send signals to guest threads (suspend and read
  instead); no builds while the game runs from the checkout or dist.

## Part 0: stall report and baseline

- `tools/stall_report.py <game log>`: classifies each spike line by cause (fault wait, drawable
  wait, frames-ahead, main thread busy, other game thread busy, compile wait, area load, other) and
  prints counts and milliseconds per cause, plus the Frame stats windows' FPS distribution
  (median, lowest, windows under 57/50). Unit-tested on recorded lines (`tests/test_stall_report.py`).
- Fault breakdown counters (shared block, reported in the spike line and Frame stats): per fault,
  (1) ring push to host pickup, (2) host waiting for cache locks, (3) invalidation work,
  (4) protect relay applied by the game and reply wake-up. Totals and the worst fault per window.
- Baseline recorded in FINDINGS for the three scenes.

## Part 1: page-fault stalls

Today: game write fault (Rosetta signal) → fault ring → host fault thread → `Rasterizer::OnWriteFault`
→ buffer and texture cache invalidation under the locks the recording thread (`bb:DrawRec`) holds
while it records → protect relay back to the game (mprotect there) → reply wakes the faulting thread.

Fixes, in this order, each gated by what the Part 0 breakdown shows:

- **F1 priority and wake-up** (`BB_FAULT_QOS`, `BB_FAULT_SPIN_US`): `QOS_CLASS_USER_INTERACTIVE`
  for the host fault thread and the game's protect-applying thread; spin a few microseconds on the
  reply and ring words before `os_sync_wait_on_address`.
- **F2 answer without waiting for recording** (`BB_FAULT_DEFER`): the fault thread records the
  range as CPU-dirty in a pending-invalidation table with its own small lock and answers at once;
  the recording thread applies pending invalidations before any use of an overlapping range (draw
  preparation lookup, uploads) and at each submit. Unit tests for the table (insert, merge,
  overlap query, drain order).
- **F3 game-side unprotect for buffer-only pages** (`BB_FAULT_LOCAL`): the host publishes a shared
  bitmap of pages that hold textures or GPU-written data; for pages outside it the game unprotects
  locally and posts an asynchronous invalidation record (no reply wait). Pages in the bitmap keep the
  full path. (An earlier game-side fast path was dropped because its 256 KB window covered
  GPU-written images and re-uploaded stale memory over them: the bitmap is the fix.)
- **F4 fewer faults** (`BB_HOT_PAGES`): pages that fault every frame stay unprotected and are
  compared or re-uploaded on use (the existing "hot pages" counter reads 0 today: find out why);
  review the `ExtendWriteFault` window.

Success: fault wait in slow frames from 5.8 ms median to under 1 ms, no screenshot difference.
Stop at the first fix that reaches it.

## Part 2: CPU placement, presentation, area loads

- **Thread QoS** (`BB_PREP_QOS`, `BB_GAME_QOS`): draw-preparation workers and scanner run at
  `QOS_CLASS_BACKGROUND` today (efficiency cores, lowest priority); try `UTILITY` and
  `USER_INITIATED`. Game main thread, `GXRenderThread` and `bb:DrawRec` at `USER_INTERACTIVE`
  (today only FMOD threads are boosted). Check on battery as well as AC.
- **Drawables and pacing** (`BB_DRAWABLES`): three drawables in a window too (today 2 windowed,
  3 in full screen), full screen against window, and the PC port's present pacing (bloodborne_pc
  `00092ba`: never two flips closer than the period). Keep what cuts drawable waits without more
  input lag.
- **Area loads** (`BB_UPLOAD_BUDGET_MB`): spread texture creation and uploads over frames with a
  per-frame budget on the copy threads; store compute pipelines in the Metal binary archive too
  (#129) to remove the first minutes' compile hitches.

Success: fewer slow frames in the "main thread busy" and "drawable" classes; area entries under
50 ms.

## Part 3: GPU fixed cost (only if slow windows are still GPU-bound)

In order: skip draws that write nothing (bloodborne_pc `79c250c`, safe here because occlusion
queries answer fixed values); one compute encoder for consecutive dispatches; tessellation kernels
before their render pass; narrower ordering barriers (each command waits only for its conflicts).
Target −1.5 to −3 ms GPU a frame.

From bloodborne_pc only what hits a measured cause: present pacing (`00092ba`), skipping empty
draws (`79c250c`), the indirect-dispatch guard (`7d6d64e`, stability). Not taken: Reflex/Anti-Lag/VRR
(Vulkan/PC), SSR pixel blocks (SSR off by default, a 4K gain), early submit (latency; reconsidered
only if the report shows the GPU idle while recording).

## Milestones

0. Stall report, fault counters, baseline.
1. F1, thread QoS, drawables (cheap) → user plays ~10 min.
2. F2-F4 as the numbers say → user plays again.
3. Area loads.
4. GPU fixed cost, if needed.

Stop when the goal is met.

## Out of scope

A renderer rewrite, static recompilation, Metal 4, image quality headroom beyond the goal.
