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
