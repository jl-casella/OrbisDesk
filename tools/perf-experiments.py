#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare independent on/off runs and compare saved performance evidence. Never contacts a console."""
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import re

FLAGS = ('submit_batch', 'copy_coalesce', 'stream_updates', 'upload_onion', 'wait_spin')


def fields(line):
    return {key: int(value) if re.fullmatch(r'-?\d+', value) else value
            for key, value in re.findall(r'(\w+)=([^\s]+)', line)}


def analyse(path, start=0, end=float('inf')):
    raw = path.read_bytes()
    lines = raw.decode('utf-8', errors='replace').splitlines()
    windows, presents, cache, neo, experiments, backends, work, batches = [], [], [], [], [], [], [], []
    version = None
    for line in lines:
        row = fields(line)
        if 'app_version=' in line:
            version = row.get('app_version')
        if 'PWEXPERIMENT version=' in line:
            experiments.append(row)
        if line.startswith('PWEXPBACKEND version='):
            backends.append(row)
        if line.startswith('PWCACHE '):
            cache.append(line)
        if 'PWNEO ' in line:
            neo.append(line)
        if line.startswith('PWEXPWORK '):
            work.append(row)
        if line.startswith('PW_VK_BATCH version='):
            batches.append(row)
        t = row.get('end_us')
        # Only wholly enclosed windows: startup/partial boundary windows cannot contaminate a route.
        if not isinstance(t, int):
            continue
        if line.startswith('PWPERF window_ms=') and row.get('frames', 0) > 0:
            if t-row['window_ms']*1000 >= start*1e6 and t <= end*1e6:
                windows.append(row)
        if line.startswith('PWPRESENT window_us='):
            if t-row['window_us'] >= start*1e6 and t <= end*1e6:
                presents.append(row)
    duration = sum(w['window_ms'] for w in windows)
    sums = {k: sum(w.get(k, 0) for w in windows) for k in
            ('frames','compiles','compile_ms','misses','miss_ms','disk','cached','hitches','hitches_with_compile','over_50ms','over_100ms','over_250ms')}
    gpu = [(w['gpu_busy_pct'],w['window_ms']) for w in windows if w.get('gpu_busy_pct',-1)>=0]
    gpu_duration = sum(ms for _,ms in gpu)
    callback = sum(w.get('callback_us',0) for w in presents)
    limiter = sum(w.get('limiter_us',0) for w in presents)
    return {'path':str(path),'sha256':hashlib.sha256(raw).hexdigest(),'app_version':version,
            'selection_seconds':[start, None if end==float('inf') else end],
            'experiment_markers':experiments,'backend_markers':backends,
            'identity':'recorded' if experiments and backends else 'legacy_or_incomplete_identity',
            'neo_markers':neo,'cache_markers':list(dict.fromkeys(cache)),
            'windows':len(windows),'seconds':duration/1000,'source_fps':sums['frames']*1000/duration if duration else None,
            'max_frame_ms':max((w.get('frame_us_max',0) for w in windows),default=0)/1000,
            'gpu_busy_pct_weighted':sum(p*ms for p,ms in gpu)/gpu_duration if gpu_duration else None,
            'limiter_share_callback':limiter/callback if callback else None,
            'sums':sums,'backend_last_cumulative':work[-10:],'batch_last_cumulative':batches[-1:] or [],
            'limits':['compile_ms is aggregate wall time across workers, not blocked main-thread time',
                      'hitches_with_compile is correlation', 'GPU busy is uncalibrated title GFX telemetry',
                      'FPS is source presents, not generated frames; no per-frame percentiles from window summaries',
                      'backend totals cover the whole process, not the selected route']}


def matrix(output):
    output.mkdir(parents=True, exist_ok=False)
    runs=[]
    for bits in itertools.product((0,1), repeat=len(FLAGS)):
        mask=sum(bit<<i for i,bit in enumerate(bits))
        for limit,fg in itertools.product(('30','off'),(0,1)):
            run=f'm{mask:02d}-limit{limit}-fg{fg}'
            content=f'run={run}\ntrace=1\nlimit={limit}\nfg={fg}\n'+''.join(f'{key}={bit}\n' for key,bit in zip(FLAGS,bits))
            (output/(run+'.txt')).write_text(content,encoding='utf-8',newline='\n')
            runs.append({'run':run,'flags':dict(zip(FLAGS,bits)),'limit':limit,'fg':fg,'config_sha256':hashlib.sha256(content.encode()).hexdigest(),
                         'config':run+'.txt','repetitions':3,'cache_passes':['first_route','repeat_after_title_restart']})
    (output/'matrix.json').write_text(json.dumps({'schema':1,'runs':runs,'console_control_file':'/data/orbisdesk/perf-experiments.txt',
        'procedure':['Install matching runtime and package before testing. Do not mix old Mesa libraries.',
                     'Close OrbisDesk completely before changing the control file; no live switching.',
                     'Run all-off and then each single bit first; combinations are optional later.',
                     'Use the same save, route, renderer, resolution, Neo setting and capture interval.',
                     'Keep the cache; record first and warm passes. Never delete user cache automatically.',
                     'Check PWEXPERIMENT and PWNEO, then PWFPS/PWFG for actual pacing.',
                     'Repeat all-off at the end to check drift. Test close/reopen and desktop responsiveness.']},indent=2)+'\n')
    return {'directory':str(output),'runs':len(runs)}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest='command',required=True)
    mat=sub.add_parser('matrix');mat.add_argument('--out',type=Path,required=True)
    ana=sub.add_parser('analyse');ana.add_argument('logs',type=Path,nargs='+')
    ana.add_argument('--start',type=float,default=0);ana.add_argument('--end',type=float,default=float('inf'))
    ana.add_argument('--out',type=Path)
    args=parser.parse_args()
    if args.command=='matrix':
        result=matrix(args.out)
    else:
        if args.start<0 or args.end<=args.start:parser.error('Require 0 <= start < end')
        result={'schema':1,'runs':[analyse(p,args.start,args.end) for p in args.logs],
                'comparison':'Descriptive only. Different scenes, builds, Neo, caches or pacing are not a causal A/B.'}
    text=json.dumps(result,indent=2)+'\n'
    if getattr(args,'out',None) and args.command=='analyse':args.out.write_text(text)
    else:print(text,end='')


if __name__=='__main__':main()
