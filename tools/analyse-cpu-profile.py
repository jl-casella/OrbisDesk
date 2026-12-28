#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Analyse cumulative thread CPU counters and elapsed WoW64 buckets separately."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def fields(line):
    return dict(re.findall(r'(\w+)=([^\s]+)', line))


def analyse(path, start=0, end=float('inf')):
    raw = Path(path).read_bytes()
    cpu_previous, native_previous, anchors = {}, {}, {}
    cpu, native, rejected, controls = [], [], [], []
    cpu_keys = ('user_us', 'kernel_us', 'io_in_blocks', 'io_out_blocks',
                'voluntary', 'involuntary', 'minor_faults', 'major_faults')
    native_keys = ('host_calls', 'guest_calls', 'host_sysarch_ticks',
                   'guest_sysarch_ticks', 'unix_calls', 'syscall_calls',
                   'unix_host_ticks', 'syscall_host_ticks', 'other_host_ticks')

    def enclosed(a, b):
        return a is not None and b is not None and a >= start*1e6 and b <= end*1e6

    for number, line in enumerate(raw.decode('utf-8', errors='replace').splitlines(), 1):
        if 'PWCPUPROFILE enabled=' in line:
            controls.append(fields(line))
            # Relaunches have fresh cumulative counters, even if IDs are reused.
            cpu_previous.clear(); native_previous.clear(); anchors.clear()
        kind = 'cpu' if 'PWTHREADPERF ' in line else 'native' if 'PW_NATIVE_PROFILE version=2 ' in line else None
        if not kind:
            continue
        row = fields(line)
        try:
            tid = int(row['wine_tid' if kind == 'cpu' else 'tid'], 16)
            if kind == 'cpu':
                if row.get('cpu_available') == '0':
                    anchors.pop(tid, None)
                    for k in list(cpu_previous):
                        if k[0] == tid: del cpu_previous[k]
                    rejected.append({'line': number, 'reason': 'thread CPU unavailable'})
                    continue
                key = (tid, int(row['native_tid']))
                now = {k: int(row[k]) for k in (*cpu_keys, 'wall_us')}
                anchors[tid] = now['wall_us']
                old = cpu_previous.get(key)
                cpu_previous[key] = now
                if old is None: continue
                span = now['wall_us']-old['wall_us']
                delta = {k: now[k]-old[k] for k in cpu_keys}
                if span <= 0 or min(delta.values()) < 0 or delta['user_us']+delta['kernel_us'] > span*1.05:
                    rejected.append({'line': number, 'reason': 'CPU reset, invalid clock or reused thread'})
                    continue
                if enclosed(old['wall_us'], now['wall_us']):
                    cpu.append({'wine_tid': f'{tid:04x}', 'native_tid': key[1],
                                'start_us': old['wall_us'], 'end_us': now['wall_us'],
                                'wall_us': span, **delta,
                                'cpu_pct_one_core': 100*(delta['user_us']+delta['kernel_us'])/span})
            else:
                key = (tid, int(row['teb'], 16), int(row['tsc_hz']))
                now = {k: int(row[k]) for k in (*native_keys, 'tsc')}
                now['wall_us'] = anchors.get(tid)
                old = native_previous.get(key)
                native_previous[key] = now
                if old is None: continue
                ticks = now['tsc']-old['tsc']
                delta = {k: now[k]-old[k] for k in native_keys}
                if key[2] <= 0 or ticks <= 0 or min(delta.values()) < 0:
                    rejected.append({'line': number, 'reason': 'native profile reset or invalid timebase'})
                    continue
                if not enclosed(old['wall_us'], now['wall_us']): continue
                seconds = ticks/key[2]
                buckets = {k: delta[k]/key[2] for k in native_keys if k.endswith('_ticks')}
                native.append({'wine_tid': f'{tid:04x}', 'teb': f'{key[1]:x}',
                               'start_us': old['wall_us'], 'end_us': now['wall_us'],
                               'seconds': seconds, 'tsc_hz': key[2],
                               'elapsed_seconds': buckets,
                               'unix_calls_per_second': delta['unix_calls']/seconds,
                               'syscall_calls_per_second': delta['syscall_calls']/seconds,
                               'host_crossings_per_second': delta['host_calls']/seconds})
        except (KeyError, ValueError):
            rejected.append({'line': number, 'reason': 'incomplete or malformed '+kind+' report'})
    summaries = []
    for key in sorted({(r['wine_tid'], r['native_tid']) for r in cpu}):
        rows = [r for r in cpu if (r['wine_tid'], r['native_tid']) == key]
        wall = sum(r['wall_us'] for r in rows)
        user, kernel = (sum(r[k] for r in rows) for k in ('user_us', 'kernel_us'))
        summaries.append({'wine_tid': key[0], 'native_tid': key[1], 'samples': len(rows),
                          'observed_seconds': wall/1e6, 'user_seconds': user/1e6,
                          'kernel_seconds': kernel/1e6,
                          'cpu_pct_one_core': 100*(user+kernel)/wall,
                          'peak_interval_cpu_pct': max(r['cpu_pct_one_core'] for r in rows)})
    summaries.sort(key=lambda r: r['cpu_pct_one_core'], reverse=True)
    return {'schema': 1, 'path': str(path), 'sha256': hashlib.sha256(raw).hexdigest(),
            'selection_seconds': [start, None if end == float('inf') else end],
            'control_markers': controls, 'threads': summaries, 'cpu_intervals': cpu,
            'native_elapsed_intervals': native, 'rejected_reports': rejected,
            'limitations': [
                '100% CPU means one core; thread coverage is incomplete and cannot be summed into process utilisation.',
                'Only wholly enclosed consecutive intervals are selected; first samples are baselines.',
                'WoW64 buckets measure elapsed time including blocking, not CPU work or exclusive wait time.',
                'Native elapsed intervals use the preceding same-thread CPU hook as process-time anchor.',
                'Threads report at host transitions; pure guest loops, idle threads and native-only workers may be absent.',
                'Counter responses are not an independent absolute calibration; compare a diagnostic-off run for overhead.']}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--start', type=float, default=0)
    parser.add_argument('--end', type=float, default=float('inf'))
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    if args.start < 0 or args.end <= args.start: parser.error('invalid process-time interval')
    result = analyse(args.log, args.start, args.end)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps({'threads': result['threads'], 'cpu_samples': len(result['cpu_intervals']),
                      'elapsed_samples': len(result['native_elapsed_intervals']),
                      'rejected': len(result['rejected_reports'])}, indent=2))


if __name__ == '__main__':
    main()
