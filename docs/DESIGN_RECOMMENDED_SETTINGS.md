# Recommended settings

The launcher picks the output resolution, upscaler, quality level and frame rate cap for the Mac it
runs on (`launcher/Model/MacHardware.swift`, `launcher/Model/Recommendation.swift`). The PC port
does the same from GPU score tables (`bloodborne_pc/launcher/bbport_hardware.py`); Macs have one GPU
family, so here one frame-time formula with a few calibration constants replaces the tables.

## When

- First start (no `bbport.ini`): applied without asking.
- "Recommended Settings…" (Display section): a sheet with the Mac, the profile and every change; Apply.
- `launch.conf` `BB_HARDWARE` (chip|GPU cores|GB) differs from this Mac: the sheet asks ("Keep My
  Settings" remembers this Mac). Settings from before this feature: the Mac is recorded, no question.

## The formula

- GPU speed (M1-equivalent cores): GPU cores × generation factor, or measured: from the benchmark's
  throughput pass (1920 × 1080 native, uncapped), the newest run on the same chip, core count and
  memory without extra BB_ variables: speed = 48 × 2.0736 / (1000 / FPS − 5), the frame time less
  the fixed part (at least 0.5 ms).
- Generation factors (M1 = 1): M2 1.15, M3 1.35, M4 1.5, M5 1.36 (measured); newer chips use the
  newest factor. Without a core count: base 8, Pro 14, Max 30, Ultra 60.
- Frame time (GPU ms, standing where the constants were measured) = 5 + 48 / speed × (render
  megapixels + 0.19 × output megapixels when MetalFX upscales). A frame has a fixed part that does
  not shrink with resolution, so lowering the quality level saves less than the pixel count says.
- A profile fits a frame rate cap when frame time × 1.59 (the heaviest play against that stand)
  ≤ 0.90 × 1000 / cap. For 60 FPS, then 30: the largest output that fits, then its largest render
  (outputs of the in-game list, quality levels Native AA to Performance, at least 480 lines).
  Native AA = upscaler off; the others use MetalFX (temporal).
- Limits: output no larger than the main display; at most 1080p with 24 GB or less, 720p with 8 GB
  or less (docs/FINDINGS.md "16 GB Macs"). Nothing fits: 720p MetalFX Quality at 30, with a warning.

## What it changes

Output, upscaler, quality, frame rate cap, ultrawide off, fixed game timing, texture compression on.
Effects, controls, full screen, live resolution, field of view, cheats and mods stay the player's.

## Calibration

From docs/FINDINGS.md, 2026-12-07 ("recommended settings calibration" and "what buys headroom on
the M5"). The first model (rendered megapixels × FPS per core, 0.85 safety) recommended MetalFX
Quality on the M5 Air, which dipped to 40-50 FPS in play; this one replaced it the same day.

- Fixed part 5 ms: M5 5.1 ms (1080p vs 720p native), M4 Max 4.5 ms (1080p vs 1440p native, GPU
  time 6.1 / 7.39 ms, 2026-11-18). It barely changes between the two chips: per-frame overhead, not
  shading work.
- 48 ms per megapixel per M1-equivalent core: the M4 Max's 0.8 ms/MP × 40 cores × 1.5.
- M5 factor 1.36: its 4.4 ms/MP on 8 cores against that (48 / (8 × 4.4)). Lower per core than the
  M4 Max's estimated 1.5; the Max chips' bandwidth and cache likely explain it. Measure an M5 Pro/Max
  before trusting the factor for them.
- MetalFX 0.19 render megapixels per output megapixel: M5 at 1080p, MetalFX Quality 10.9 ms against
  a native 1280 × 720 frame's 9.2 ms; MetalFX Performance then predicts 9.0 ms (measured 8.9).
- Play 1.59: 10 minutes of play with MetalFX Quality, heaviest 5-second window 17.35 ms GPU, against
  10.9 ms at the stand. 0.90 of the frame: single frames run heavier than a window's average.
- Game effects (SSAO, DoF, motion blur, dynamic shadows, chromatic aberration) cost the M5 only
  0.1-0.3 ms together, so the recommendation leaves them alone.
- Result for the M5 Air (8-core GPU, 16 GB): 1920 × 1080, MetalFX Performance, 60 FPS cap (heaviest
  play ~14.4 ms by the formula).
- M1-M4 factors (1.0, 1.15, 1.35, 1.5) are still estimates from Apple's published GPU gains. Each
  newly measured Mac goes into docs/FINDINGS.md; adjust its `generationFactors` entry (and the test
  table in `launcher/Tests/main.swift`) when its measured per-pixel cost is more than 25% from the
  estimate.
