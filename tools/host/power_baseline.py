#!/usr/bin/env python3
"""Low-power clean-profile baseline regression checker.

Validates captured BLE telemetry CSV(s) (power-monitor firmware) against the
verified idle-on-battery baseline: valid gauge, near-zero CPU load, steady
10 Hz net-core heartbeat, no charging, cooling/stable temperature and low
voltage slope. Exit 0 = PASS, 1 = FAIL, 2 = usage/input error.
"""
from __future__ import annotations

import argparse
import csv
import json
import pathlib
import statistics


def analyze(path: pathlib.Path, args) -> dict:
    rows = list(csv.DictReader(path.open()))
    if len(rows) < args.min_samples:
        return {'path': str(path), 'pass': False,
                'reason': f'only {len(rows)} samples (< {args.min_samples})'}
    # Skip pre-unplug / non-battery phase rows in A/B logs when phase column exists.
    if 'phase' in rows[0] and args.phase:
        selected = [r for r in rows if r.get('phase') in args.phase.split(',')]
        if selected:
            rows = selected
    valid = [int(r['valid']) for r in rows]
    rc = [int(float(r.get('rc', 0))) for r in rows]
    charging = [int(r['charging']) for r in rows]
    cpu = [int(r['cpu_load_permille']) for r in rows]
    mv = [int(r['mv']) for r in rows]
    temp = [float(r['temp_c']) for r in rows]
    uptime = [int(r['uptime_ms']) for r in rows]
    net = [int(r['net_hb']) for r in rows]
    cur = [int(r['current_ma']) for r in rows]
    failures = []
    if any(v != 1 for v in valid):
        failures.append('invalid gauge samples')
    if any(v != 0 for v in rc):
        failures.append('gauge read rc nonzero')
    if args.require_battery and any(v != 0 for v in charging):
        failures.append('charging flag set in battery baseline')
    cpu_max = max(cpu)
    cpu_avg = statistics.mean(cpu)
    if args.max_cpu_permille is not None and cpu_max > args.max_cpu_permille:
        failures.append(f'cpu max {cpu_max} permille > {args.max_cpu_permille}')
    if args.max_avg_cpu_permille is not None and cpu_avg > args.max_avg_cpu_permille:
        failures.append(f'cpu avg {cpu_avg:.2f} > {args.max_avg_cpu_permille} permille')
    dt_s = (uptime[-1] - uptime[0]) / 1000.0
    net_hz = 0.0
    slope = 0.0
    if dt_s <= 0:
        failures.append('non-monotonic uptime')
    else:
        net_hz = (net[-1] - net[0]) / dt_s
        if not (args.min_net_hz <= net_hz <= args.max_net_hz):
            failures.append(f'net heartbeat {net_hz:.2f} Hz outside '
                            f'{args.min_net_hz}..{args.max_net_hz}')
        slope = (mv[-1] - mv[0]) / (dt_s / 60.0)
        if abs(slope) > args.max_voltage_slope_mv_per_min:
            failures.append(f'voltage slope {slope:.2f} mV/min > '
                            f'{args.max_voltage_slope_mv_per_min}')
    t_start, t_end = temp[0], temp[-1]
    if t_start > args.max_temp_c or t_end > args.max_temp_c:
        failures.append(f'temperature above {args.max_temp_c} C')
    if args.require_cooling_or_stable and t_end > t_start + args.temp_rise_tolerance_c:
        failures.append(f'temperature rose {t_start}->{t_end} C')
    if args.max_abs_current_ma is not None and any(abs(v) > args.max_abs_current_ma for v in cur):
        failures.append(f'current magnitude > {args.max_abs_current_ma} mA')
    return {
        'path': str(path),
        'pass': not failures,
        'failures': failures,
        'samples': len(rows),
        'duration_s': round(dt_s, 2),
        'valid_all': all(v == 1 for v in valid),
        'charging_samples': sum(charging),
        'cpu_permille_max': cpu_max,
        'cpu_permille_avg': round(cpu_avg, 3),
        'net_hz': round(net_hz, 3),
        'mv_start': mv[0],
        'mv_end': mv[-1],
        'mv_slope_mv_per_min': round(slope, 2),
        'temp_start_c': t_start,
        'temp_end_c': t_end,
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('csv', nargs='+', type=pathlib.Path)
    ap.add_argument('--min-samples', type=int, default=10)
    ap.add_argument('--max-cpu-permille', type=int, default=10,
                    help='max instantaneous CPU load permille (default 10 = 1.0%)')
    ap.add_argument('--max-avg-cpu-permille', type=float, default=5.0)
    ap.add_argument('--max-voltage-slope-mv-per-min', type=float, default=15.0)
    ap.add_argument('--min-net-hz', type=float, default=8.0)
    ap.add_argument('--max-net-hz', type=float, default=12.0)
    ap.add_argument('--max-temp-c', type=float, default=45.0)
    ap.add_argument('--temp-rise-tolerance-c', type=float, default=0.5)
    ap.add_argument('--max-abs-current-ma', type=int, default=2)
    ap.add_argument('--phase', default=None,
                    help='comma-separated phase names to select (default: whole file)')
    ap.add_argument('--allow-charging', action='store_true')
    ap.add_argument('--no-cooling-requirement', action='store_true')
    ap.add_argument('--json', action='store_true')
    args = ap.parse_args()
    args.require_battery = not args.allow_charging
    args.require_cooling_or_stable = not args.no_cooling_requirement
    results = []
    rc = 0
    for path in args.csv:
        try:
            res = analyze(path, args)
        except (OSError, KeyError, ValueError) as exc:
            res = {'path': str(path), 'pass': False, 'reason': f'{type(exc).__name__}: {exc}'}
        results.append(res)
        if not res['pass']:
            rc = 1
    if args.json:
        print(json.dumps(results, indent=2, sort_keys=True))
    else:
        for r in results:
            status = 'PASS' if r['pass'] else 'FAIL'
            print(f"{status} {r['path']}")
            if 'failures' in r:
                print(f"  samples={r['samples']} duration_s={r['duration_s']} "
                      f"cpu_max_permille={r['cpu_permille_max']} "
                      f"cpu_avg_permille={r['cpu_permille_avg']} "
                      f"net_hz={r['net_hz']} mv={r['mv_start']}->{r['mv_end']} "
                      f"slope_mv_per_min={r['mv_slope_mv_per_min']} "
                      f"temp={r['temp_start_c']}->{r['temp_end_c']}C "
                      f"charging_samples={r['charging_samples']}")
                for f in r['failures']:
                    print('  FAIL:', f)
            else:
                print('  reason:', r.get('reason'))
    return rc


if __name__ == '__main__':
    raise SystemExit(main())
