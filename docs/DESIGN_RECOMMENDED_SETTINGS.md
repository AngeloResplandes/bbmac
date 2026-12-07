# Recommended settings

The launcher picks the output resolution, upscaler, quality level and frame rate cap for the Mac it
runs on (`launcher/Model/MacHardware.swift`, `launcher/Model/Recommendation.swift`). The PC port
does the same from GPU score tables (`bloodborne_pc/launcher/bbport_hardware.py`); Macs have one GPU
family, so here one formula with a calibration constant replaces the tables.

## When

- First start (no `bbport.ini`): applied without asking.
- "Recommended Settings…" (Display section): a sheet with the Mac, the profile and every change; Apply.
- `launch.conf` `BB_HARDWARE` (chip|GPU cores|GB) differs from this Mac: the sheet asks ("Keep My
  Settings" remembers this Mac). Settings from before this feature: the Mac is recorded, no question.

## The formula

- Capacity (rendered megapixels × FPS): GPU cores × generation factor × 5.1, or measured: the
  benchmark's throughput pass (1920 × 1080 native, uncapped) average FPS × 2.0736, from the newest
  run on the same chip, core count and memory without extra BB_ variables.
- Generation factors (M1 = 1): M2 1.15, M3 1.35, M4 1.5, M5 3.5 (measured); newer chips use the newest factor.
  Without a core count: base 8, Pro 14, Max 30, Ultra 60.
- Budget = capacity × 0.85 / cap. For 60 FPS, then 30: the largest render (outputs of the in-game
  list, quality levels Native AA to Performance, at least 480 lines) within the budget; ties go to the
  wider output. Native AA = upscaler off; the others use MetalFX (temporal).
- Limits: output no larger than the main display; at most 1080p with 24 GB or less, 720p with 8 GB
  or less (docs/FINDINGS.md "16 GB Macs"). Nothing fits: 720p MetalFX Quality at 30, with a warning.

## What it changes

Output, upscaler, quality, frame rate cap, ultrawide off, fixed game timing, texture compression on.
Effects, controls, full screen, live resolution, field of view, cheats and mods stay the player's.

## Calibration

Calibrated 2026-12-07 (docs/FINDINGS.md, "Recommended settings calibration"):

- 5.1 is anchored on the M4 Max's GPU time at 1080p native, uncapped (~6.8 ms a frame; its FPS is
  game-CPU-limited there): 1000 / 6.8 × 2.0736 / (40 × 1.5). The first value, 2.1, came from a
  2026-10-13 build that ran at half today's speed.
- M5 (8-core GPU, 16 GB) measured 68.8 FPS at 1080p native, uncapped, GPU-bound (14.1 ms a frame):
  capacity 142.7, factor 142.7 / (8 × 5.1) = 3.5. It is not a hardware ratio: the M4 Max spends most
  of its 6.8 ms on a fixed per-frame cost, which the per-pixel model folds into the factors.
- The cost is not proportional to pixels: on the M5, 720p native took ~9.1 ms against 14.1 ms at
  1080p, so about 5 ms a frame does not depend on resolution. The model stays per-pixel (simpler,
  conservative at the M5's recommendation); a fixed + per-pixel model needs data from more Macs.
- M1-M4 factors (1.0, 1.15, 1.35, 1.5) are still estimates from Apple's published GPU gains. Each
  newly measured Mac goes into docs/FINDINGS.md; adjust its `generationFactors` entry (and the test
  table in `launcher/Tests/main.swift`) when its measured capacity is more than 25% from the estimate.
