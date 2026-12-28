#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic temporary parser fixtures only, never physical acceptance evidence."""
import importlib.util,json,tempfile,csv
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('parallel_benchmark',ROOT/'tools/parallel-benchmark.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
def main():
    with tempfile.TemporaryDirectory() as name:
        root=Path(name);(root/'results').mkdir();(root/'native').mkdir();request=b'session=parser-test\n';(root/'request.txt').write_bytes(request)
        p=dict(schema=1,session='parser-test',stages=m.stages('parser-test'),request_sha256=m.sha(request),app_version='00.00',compiled_code_hash='synthetic-test',warmup_ms=250,measure_ms=1000)
        (root/'plan.json').write_text(json.dumps(p))
        for s in p['stages']:
            base=root/'results'/f'parser-test-s{s["step"]:02d}';marker=f'schema=1\nsession=parser-test\nstep={s["step"]}\nflags={s["flags"]}\ncpu_flags=3\nstatus=pass\n';base.with_suffix('.complete').write_text(marker)
            base.with_suffix('.done').write_text(f'session=parser-test\nstep={s["step"]}\nflags=3\nreference=0\nstatus=pass\n')
            lines=[f'PWCPUBENCH schema=1 session=parser-test step={s["step"]} flags=3 actual=3 arch=32 reference=0 run={s["run"]} warmup_ms=250 measure_ms=1000 qpf=1000000','correctness_abandon=pass'];rows=[]
            for i,case in enumerate(m.cpu.CASES):
                workers=1 if i<14 else (2,4,6)[(i-14)%3];lines.append(f'case={case} status=pass workers={workers} samples={workers} operations={workers*256} elapsed_ms=1000')
                rows.extend([case,w,0,256,256] for w in range(workers))
            base.with_suffix('.log').write_text('\n'.join(lines+['status=pass'])+'\n')
            with base.with_suffix('.csv').open('w',newline='') as f:w=csv.writer(f);w.writerow(['case','worker','sample','operations','batch_us']);w.writerows(rows)
            with base.with_suffix('.graphics.csv').open('w',newline='') as f:
                w=csv.writer(f);w.writerow(['case','worker','sample','draws','enqueue_us','complete_us'])
                for case,workers in (('d3d9_draw',1),('d3d9_dynamic',1),('d3d9_fanout2',2)):
                    for worker in range(workers):w.writerows([case,worker,j,256,100,200] for j in range(48))
            (root/'native'/f'run-{s["step"]:04d}.log').write_text(f'W303 app_version=00.00 code_hash=synthetic-test\nPWEXPERIMENT version=1 run={s["run"]} flags=2 limit=0 fg=0\nW303 launch_arg --wine-exe=C:\\orbis\\parallelbench32.exe\nPWPARALLEL version=1 flags={s["flags"]} accepted=1 cpu_flags=3\nPWCPUSYNC version=1 flags=3 accepted=1\nPWPARALLELWORK version=1 hits=10\ninfo: PWDXVKPAR version=1 cs_wake={int(bool(s["flags"]&2))} notifications=2 suppressed=10\n')
        m.analyse_folder(root);a=json.loads((root/'analysis.json').read_text());assert len(a['rows'])==27 and len(a['summary'])==78 and all(x['median_change_pct']==0 for x in a['summary'])
        short=root/'results/parser-test-s04.log';original_short=short.read_text();short.write_text(original_short.replace('case=wait_any status=pass workers=1 samples=1 operations=256 elapsed_ms=1000','case=wait_any status=pass workers=1 samples=1 operations=256 elapsed_ms=999.9932'))
        try:m.cpu.validate_step(p,dict(p['stages'][4],flags=3),root/'results',require_native=False)
        except ValueError:pass
        else:raise AssertionError('Strict parser accepted short measurement')
        m.analyse_folder(root);a=json.loads((root/'analysis.json').read_text());case=next(r for r in a['summary'] if r['flags']==2 and r['case']=='wait_any');assert not case['eligible'] and case['complete_repeats']==2
        assert next(r for r in a['comparisons'] if r['flags']==2 and r['case']=='wait_any' and r['steps'][0]==3)['change_pct'] is None
        short.write_text(original_short)
        path=root/'native/run-0004.log';original=path.read_text();path.write_text(original.replace('suppressed=10','suppressed=0'))
        try:m.analyse_folder(root)
        except ValueError as e:assert 'never exercised' in str(e)
        else:raise AssertionError('Missing wake hits accepted')
        path.write_text(original);done=root/'results/parser-test-s00.complete';done.write_bytes(done.read_bytes()+b'\0')
        try:m.analyse_folder(root)
        except ValueError as e:assert 'complete marker' in str(e)
        else:raise AssertionError('Corrupt marker accepted')
        print('PASS: synthetic parser fixtures, 27-stage comparisons, missing path hits and corrupt completion rejected')
if __name__=='__main__':main()
