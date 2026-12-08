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
    mode=(BB_BENCHMARK=traversal BB_BENCH_MIN_DRAWS=300 "BB_PAD_REPLAY=$PWD/benchmark/route.pad" BB_FPS=60)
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
cat > "$P/$name.ini" <<EOT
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
EOT
status=0
env BB_DATA_DIR="$data" BB_USER_DIR="$data/user" BB_SAVE_DIR="$data/user/savedata" BB_CONFIG="$P/$name.ini" \
    BB_BENCH_OUT="$P/$name.csv" BB_FRAME_STATS=1 BB_MODS_ENABLED=0 BB_PATCHES_DIR="$P/no-patches" \
    "${mode[@]}" "$@" bash run.sh > "$P/$name.log" 2>&1 || status=$?
grep -E '^Benchmark: (done|failed)' "$P/$name.log" | tail -1 || true
[[ $status == 0 ]] || echo "run.sh exited $status" >&2
python3 tools/stall_report.py "$P/$name.log"
