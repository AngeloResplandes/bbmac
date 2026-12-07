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

- Capacity (rendered megapixels × FPS): GPU cores × generation factor × 2.1, or measured: the
  benchmark's throughput pass (1920 × 1080 native, uncapped) average FPS × 2.0736, from the newest
  run on the same chip, core count and memory without extra BB_ variables.
- Generation factors (M1 = 1): M2 1.15, M3 1.35, M4 1.5, M5 1.8; newer chips use the newest factor.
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

The constants are provisional: 2.1 was anchored on the early M4 Max measurement (1080p native ~62 FPS,
2026-10-13); current builds stand at ~124 FPS there (game-CPU-limited, docs/FINDINGS.md "Standing
uncapped at 1080p"), so the estimate is about 2x low for Pro/Max/Ultra chips until recalibrated.
Recalibration re-anchors 2.1 on a current benchmark; the M5 measurement then checks the generation
factor. The generation factors come from Apple's published GPU gains. Each measured Mac goes into docs/FINDINGS.md
("Recommended settings calibration"); adjust `generationFactors` (and the test table in
`launcher/Tests/main.swift`) when a measured capacity is more than 25% from the estimate.
