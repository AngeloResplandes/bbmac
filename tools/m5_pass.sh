#!/usr/bin/env bash
# SPDX-FileCopyrightText: Copyright 2026 Mark Hall
# SPDX-License-Identifier: GPL-2.0-or-later
# One measured pass for the M5 stall work (docs/superpowers/specs/2026-12-07-m5-stall-optimization-design.md):
#   BB_GAME_DIR=<game> tools/m5_pass.sh <name> <route|stand> [VAR=value ...]
# route: the benchmark's Central Yharnam route at the 60 cap (benchmark/route.pad; a fresh copy of
#        benchmark/savedata each pass).
# stand: 30 s uncapped where a save loads (BB_PERF_STAND_SAVE, a savedata folder; default
#        out/macdata-calib/user/savedata), as in the recommended-settings calibration.
# route: BB_BENCH_MIN_DRAWS=300 because this scene draws ~960 per frame, below the default
#        gameplay detector's 1000 (loading and menus draw under 70, so 300 still waits for gameplay).
#        The route uses the default spike threshold at the 60 cap (1.25 x 1000/60 = 20.8 ms),
#        the same as stand's BB_SPIKE_MS=20.8.
# GPU cache: shared by every pass in out/perf/gpu-cache (symlinked as <data>/user/cache), so
#        shader/pipeline compiles do not pollute A/B passes. Seeded once from
#        out/perf/data-check-route/user/cache. `rm -rf out/perf/gpu-cache` gives a cold start.
# Caller's job: leave about 90 s between passes (thermal cool-down) and keep the Mac free.
# Exit status is the run's (the stall report is always printed).
# PRESET=N (environment): upscaler preset written to the ini (default 3, Performance).
# BALLAST_GB=N (environment, not an argument): out/mem_ballast holds N GB beside the game for the
#        whole pass, a reproducible stand-in for a browser
#        (docs/superpowers/specs/2026-12-08-m5-memory-footprint-design.md). Build it with build_macos.sh.
# Profile: 1920x1080, MetalFX Performance. Extra VAR=value pairs go to the game (A/B switches).
# Writes out/perf/<name>.{ini,log,csv} and prints the stall report. Uses only a scratch data
# folder (out/perf/data-<name>), never ~/Library/Application Support/Bloodborne.
set -euo pipefail
cd "$(dirname "$0")/.."
usage="usage: m5_pass.sh <name> <route|stand> [VAR=value ...]"
name=${1:?$usage}
kind=${2:?route or stand}
shift 2
if [[ ! $name =~ ^[A-Za-z0-9._-]+$ ]]; then
    echo "bad name '$name' (allowed: A-Za-z0-9._-)"$'\n'"$usage" >&2
    exit 2
fi
for a in "$@"; do
    if [[ ! $a =~ ^[A-Za-z_][A-Za-z0-9_]*= ]]; then
        echo "bad argument '$a' (expected VAR=value)"$'\n'"$usage" >&2
        exit 2
    fi
done
ballast=${BALLAST_GB:-0}
if [[ ! $ballast =~ ^[0-9]+(\.[0-9]+)?$ ]]; then
    echo "bad BALLAST_GB '$ballast' (a number of GB)" >&2
    exit 2
fi
: "${BB_GAME_DIR:?set BB_GAME_DIR to the game folder}"
P=$PWD/out/perf
data=$P/data-$name
rm -rf "$data"
mkdir -p "$data/user" "$P/no-patches"
if [[ ! -d $P/gpu-cache && -d $P/data-check-route/user/cache ]]; then
    cp -R "$P/data-check-route/user/cache" "$P/gpu-cache"
fi
mkdir -p "$P/gpu-cache"
ln -s "$P/gpu-cache" "$data/user/cache"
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
preset=${PRESET:-3}
sharpen=1
fps_cap=$cap
game_timing=$timing
skip_intro=1
show_fps=0
texture_compression=1
EOT
ballast_pid=
if awk -v gb="$ballast" 'BEGIN { exit !(gb > 0) }'; then
    if [[ ! -x out/mem_ballast ]]; then
        echo "out/mem_ballast missing: run bash build_macos.sh" >&2
        exit 2
    fi
    out/mem_ballast "$ballast" > "$P/$name.ballast" &
    ballast_pid=$!
    trap 'kill "$ballast_pid" 2>/dev/null || true' EXIT
    for _ in $(seq 240); do
        grep -q '^ready ' "$P/$name.ballast" && break
        if ! kill -0 "$ballast_pid" 2>/dev/null; then
            echo "mem_ballast exited before it was ready" >&2
            exit 1
        fi
        sleep 0.5
    done
    if ! grep -q '^ready ' "$P/$name.ballast"; then
        echo "mem_ballast not ready after 120 s" >&2
        exit 1
    fi
    echo "Ballast: $ballast GB"
fi
status=0
env BB_DATA_DIR="$data" BB_USER_DIR="$data/user" BB_SAVE_DIR="$data/user/savedata" BB_CONFIG="$P/$name.ini" \
    BB_BENCH_OUT="$P/$name.csv" BB_FRAME_STATS=1 BB_MODS_ENABLED=0 BB_PATCHES_DIR="$P/no-patches" \
    "${mode[@]}" "$@" bash run.sh > "$P/$name.log" 2>&1 || status=$?
if [[ -n $ballast_pid ]]; then
    kill "$ballast_pid" 2>/dev/null || true
    wait "$ballast_pid" 2>/dev/null || true
fi
grep -E '^Benchmark: (done|failed)' "$P/$name.log" | tail -1 || true
[[ $status == 0 ]] || echo "run.sh exited $status" >&2
python3 tools/stall_report.py "$P/$name.log"
exit $status
