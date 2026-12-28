#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic fixtures for the real campaign analyser; never hardware evidence."""
import csv,importlib.util,json,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('cs_benchmark',ROOT/'tools/cs-benchmark.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)

def rejected(fn):
    try:fn()
    except (ValueError,csv.Error):return
    raise AssertionError('Invalid evidence accepted')

with tempfile.TemporaryDirectory() as directory:
    root=Path(directory);(root/'results').mkdir();(root/'native').mkdir()
    request=b'session=synthetic\nrepeats=1\n';(root/'request.txt').write_bytes(request)
    p=dict(schema=1,session='synthetic',repeats=1,stages=m.stages('synthetic',1),request_sha256=m.sha(request),app_version='00.00',compiled_code_hash='synthetic',warmup_ms=100,measure_ms=500)
    m.write(root/'plan.json',p)
    for s in p['stages']:
        base=root/'results'/f'synthetic-s{s["step"]:02d}';cpu=s['cpu_flags']
        base.with_suffix('.complete').write_text(f'schema=1\nsession=synthetic\nstep={s["step"]}\nflags={s["flags"]}\ncpu_flags={cpu}\ntrace={s["trace"]}\nstatus=pass\n')
        base.with_suffix('.done').write_text(f'session=synthetic\nstep={s["step"]}\nflags={cpu}\nreference=0\nstatus=pass\n')
        lines=[f'PWCPUBENCH schema=1 session=synthetic step={s["step"]} flags={cpu} actual={cpu} arch=32 reference=0 run={s["run"]} warmup_ms=100 measure_ms=500 qpf=1000000','correctness_abandon=pass'];samples=[]
        for i,name in enumerate(m.cpu.CASES):
            workers=1 if i<14 else (2,4,6)[(i-14)%3]
            lines.append(f'case={name} status=pass workers={workers} samples={workers} operations={workers*256} elapsed_ms=500')
            samples.extend([name,w,0,256,256] for w in range(workers))
        base.with_suffix('.log').write_text('\n'.join(lines+['status=pass'])+'\n')
        with base.with_suffix('.csv').open('w',newline='') as f:
            w=csv.writer(f);w.writerow(['case','worker','sample','operations','batch_us']);w.writerows(samples)
        with base.with_suffix('.graphics.csv').open('w',newline='') as f:
            w=csv.writer(f);w.writerow(['case','worker','sample','draws','enqueue_us','complete_us'])
            for name,workers in (('d3d9_draw',1),('d3d9_dynamic',1),('d3d9_fanout2',2),('d3d9_formats',1),('d3d9_query_state',1)):
                for worker in range(workers):w.writerows([name,worker,j,256,100,200] for j in range(48))
        raw=f'W303 app_version=00.00 code_hash=synthetic\nPWEXPERIMENT version=1 run={s["run"]} flags=31 limit=0 fg=0 trace=1\nW303 launch_arg --wine-exe=C:\\orbis\\csbench32.exe\nPWPARALLEL version=1 accepted=1 flags=3 cpu_flags={cpu}\nPWCPUSYNC version=1 accepted=1 flags={cpu}\nW303 PWCPUSYNC pe_gate effective_env={cpu}\nPWCSCONFIG version=1 accepted=1 flags={s["flags"]>>1} trace={s["trace"]}\nPWPEFAST version=1 hits=20\n'
        if s['trace']:raw+='PWCSIDENT version=1 tid=88 role=dxvk-cs\nPWCSCOPE version=1 tid=88 phase=0 calls=10 elapsed_ns=20\nPWCSCODEC version=1 tid=88 calls=100 bytes=500 samples=1\nPWCSOP version=1 tid=88 opcode=8 calls=20\nPWCSFORMAT version=1 tid=88 hits=10 misses=2\nPWCSFLUSH version=1 tid=88 reason=3 calls=1024 submits=20\n'
        (root/'native'/f'run-{s["step"]:04d}.log').write_text(raw)
    m.analyse_folder(root);a=json.loads((root/'analysis.json').read_text());assert len(a['rows'])==48 and len(a['summary'])==480 and all(s['median_change_pct']==0 for s in a['summary'])
    short=root/'results/synthetic-s04.log';original=short.read_text();short.write_text(original.replace('elapsed_ms=500','elapsed_ms=499.99',1));m.analyse_folder(root)
    a=json.loads((root/'analysis.json').read_text());assert any(not s['eligible'] and s['complete_repeats']==0 for s in a['summary']);short.write_text(original)
    path=root/'native/run-0010.log';original=path.read_text();path.write_text(original.replace('hits=10 misses=2','hits=0 misses=2'));rejected(lambda:m.analyse_folder(root));path.write_text(original)
    path=root/'native/run-0001.log';original=path.read_text();path.write_text(original.replace('PWPEFAST version=1 hits=20','PWPEFAST version=1 hits=0'));rejected(lambda:m.analyse_folder(root));path.write_text(original)
    path=root/'native/run-0045.log';original=path.read_text();path.write_text(original+'PWCSCOPE version=1 phase=0 calls=1\n');rejected(lambda:m.analyse_folder(root));path.write_text(original)
    done=root/'results/synthetic-s00.complete';done.write_bytes(done.read_bytes()+b'\0');rejected(lambda:m.analyse_folder(root))
    assert len(m.stages('synthetic',3))==144 and {s['flags'] for s in m.stages('synthetic',1)}==set(range(16))
print('PASS: 48-stage synthetic comparisons, all combinations, trace cost, short timing exclusions, missing hits, quiet-mode leaks and corrupt completion rejection')

with tempfile.TemporaryDirectory() as directory:
    root=Path(directory);log=root/'scopes.log'
    log.write_text('PWCSIDENT version=1 tid=88 role=dxvk-cs\nPWCSCOPE version=1 tid=88 phase=0 calls=10 elapsed_ns=20\nPWCSCOPE version=1 tid=88 phase=0 calls=20 elapsed_ns=40\nPWCSCOPE version=1 tid=88 phase=0 calls=2 elapsed_ns=5\nPWCSCOPE version=1 tid=88 phase=0 calls=3 elapsed_ns=7\nPWCSIDENT version=1 tid=88 role=dxvk-cs\nPWCSCOPE version=1 tid=88 phase=0 calls=2 elapsed_ns=8\nPWCSCOPE version=1 tid=88 phase=99 calls=1 elapsed_ns=1\n')
    scopes=m.module('cs_profile','analyse-cs-profile.py').analyse(log)
    assert scopes['scopes'][0]['calls']==23 and scopes['scopes'][0]['inclusive_ns']==50 and len(scopes['rejected'])==2
print('PASS: CS full-log scope differences preserve thread identities and reject counter resets/invalid phases')
