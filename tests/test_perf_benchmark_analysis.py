#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Plan validation and independent recomputation of the C fixture's raw timings."""
from pathlib import Path
import argparse,csv,importlib.util,math,json,tempfile
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('bench',ROOT/'tools/perf-benchmark.py')
bench=importlib.util.module_from_spec(spec);spec.loader.exec_module(bench)
p=bench.plan('test-session',2000,8000)
assert len(p['stages'])==15
for i in range(5):assert [s['flags'] for s in p['stages'][i*3:i*3+3]]==[0,1<<i,0]
focused=bench.plan('focused',3000,15000,'copy-onion',3)
assert len(focused['stages'])==18
assert [s['flags'] for s in focused['stages']]==[0,2,0,0,8,0]*3
assert [s['case'] for s in focused['stages']]==['copy']*3+['upload']*3+['copy']*3+['upload']*3+['copy']*3+['upload']*3
assert [s['step'] for s in focused['stages']]==list(range(18))
for suite,repeats in [('other',1),('all',0),('all',6),('copy-onion',-1)]:
    try:bench.plan('test',2000,8000,suite,repeats)
    except ValueError:pass
    else:raise AssertionError((suite,repeats))
for name in ('../escape','', 'x'*25,'UPPER','a\nb'):
    try:bench.plan(name,2000,8000)
    except ValueError:pass
    else:raise AssertionError(name)
for values in ([float('nan')],[float('inf')],[-1],[]):
    try:bench.statistics(values)
    except ValueError:pass
    else:raise AssertionError(values)
assert bench.statistics([3,1,2])['p95_ms']==3
assert bench.statistics([10])['p99_ms']==10
with tempfile.TemporaryDirectory() as name:
    folder=Path(name);(folder/'native').mkdir();(folder/'results').mkdir()
    model=bench.plan('unit-simulation',100,100,'copy-onion',3)
    model.update(workload_schema=2,app_version='unit-test',compiled_code_hash='a'*64)
    (folder/'plan.json').write_text(json.dumps(model))
    for stage in model['stages']:
        step=stage['step'];case=stage['case'];mask=stage['flags'];base=f'unit-simulation-s{step:02d}'
        cpu=8 if mask else 10
        (folder/'results'/(base+'-'+case+'.csv')).write_text(f'frame,cpu_iteration_ms,gpu_span_ms,cpu_upload_ms\n0,{cpu},-1,0\n1,{cpu},-1,0\n')
        (folder/'results'/(base+'.log')).write_text(f'PWPERFBENCH schema=2 session=unit-simulation step={step} case={case} expected_flags={mask} upload_source=cpu_heap upload_pattern=indexed-v1\ndevice=unit-test present_mode=2 extent=1x1\ncase={case} status=pass samples=2 measurement_elapsed_ms=100 present_fps=20\nstatus=pass cancelled=0 failed=0\n')
        (folder/'results'/(base+'.done')).write_text(f'session=unit-simulation\nstep={step}\nflags={mask}\ncase={case}\nstatus=pass\n')
        (folder/'native'/f'run-{step:04d}.log').write_text(f'app_version=unit-test build=simulation\nPWEXPERIMENT version=1 run={stage["run"]} flags={mask} limit=0 fg=0\nPWEXPBACKEND version=1 run={stage["run"]} flags={mask} code_hash='+('a'*64)+' source_rev=unit-test\n')
    result=bench.analyse(folder)
    assert len(result['comparisons'])==6 and len(result['repeated_comparisons'])==2
    for repeated in result['repeated_comparisons']:
        assert repeated['repetitions']==3 and repeated['all_same_direction'] and math.isclose(repeated['median_latency_change_pct'],-20)
    first=folder/'results/unit-simulation-s00.log';valid=first.read_text()
    first.write_text(valid.replace('schema=2','schema=1'))
    try:bench.analyse(folder)
    except ValueError:pass
    else:raise AssertionError('Old workload schema accepted in corrected campaign')
    first.write_text(valid.replace('cpu_heap','mapped_gpu'))
    try:bench.analyse(folder)
    except ValueError:pass
    else:raise AssertionError('Uncached mapped upload source accepted')
    first.write_text(valid)
    native=folder/'native/run-0001.log';valid_native=native.read_text();native.write_text(valid_native.replace('flags=2','flags=0'))
    try:bench.analyse(folder)
    except ValueError:pass
    else:raise AssertionError('Wrong applied flags accepted')
print('PASS: temporary simulated 18-stage evidence grouped into six A/B/A triplets; wrong schema/source/backend rejected')
parser=argparse.ArgumentParser();parser.add_argument('--host-reference',type=Path);args=parser.parse_args()
if args.host_reference:
    logs=list(args.host_reference.glob('*.log'));assert len(logs)==1
    text=logs[0].read_text();assert text.endswith('status=pass cancelled=0 failed=0\n')
    header=bench.fields(text.splitlines()[0])
    if int(header['schema'])>=2:assert header['upload_source']=='cpu_heap' and header['upload_pattern']=='indexed-v1'
    summaries=[bench.fields(line) for line in text.splitlines() if line.startswith('case=')]
    assert {s['case'] for s in summaries}==set(bench.CASES)
    for summary in summaries:
        raw=args.host_reference/(logs[0].stem+'-'+summary['case']+'.csv')
        with raw.open(newline='') as stream:samples=list(csv.DictReader(stream))
        assert len(samples)==int(summary['samples'])
        cpu=bench.statistics([float(r['cpu_iteration_ms']) for r in samples])
        for calculated,recorded in (('mean_ms','cpu_mean_ms'),('p50_ms','p50_ms'),('p95_ms','p95_ms'),('p99_ms','p99_ms'),('max_ms','max_ms')):
            assert math.isclose(cpu[calculated],float(summary[recorded]),abs_tol=0.000002),(summary['case'],calculated)
        for threshold in (34,50,100,250):assert cpu[f'over_{threshold}ms']==int(summary[f'over{threshold}'])
    print('PASS: five real host GPU cases, raw CSV counts and all C percentiles/long-frame counters independently recomputed')
print('PASS: A/B/A plan, session bounds, nonfinite/negative/empty samples rejected, nearest-rank small samples')
