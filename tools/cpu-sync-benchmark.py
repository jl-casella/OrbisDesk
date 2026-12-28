#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare a CPU A/B/A campaign, arm fresh-title steps and validate saved evidence.

External driver for frozen 07.04: no package or native controller rebuild.
The title must be closed between steps. Never polls or starts a console title.
"""
import argparse,csv,datetime,ftplib,hashlib,importlib.util,io,json,math,re,statistics
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('gpu_benchmark',ROOT/'tools/perf-benchmark.py')
gpu=importlib.util.module_from_spec(spec);spec.loader.exec_module(gpu)
CASES=('manual_wait','event_cycle','set_reset','semaphore_cycle','mutex_recursive','wait_any','wait_all',
       'timeout_zero','finite_wait','alertable_wait','previous_output','access_denied','semaphore_overflow','handle_reuse',
       'mutex_contend2','mutex_contend4','mutex_contend6','private_events2','private_events4','private_events6')
SEQUENCE=(0,1,0,1,3,1,3,7,3)
CONTROL='/data/orbisdesk/'
CONFIGS=('cpu-sync-experiments.txt','cpu-profile.txt','cpu-detail.txt','perf-experiments.txt')
def sha(data):return hashlib.sha256(data).hexdigest()
def write_json(path,data):path.write_text(json.dumps(data,indent=2)+'\n')
def plan(session,repeats,warmup,measure):
    if not gpu.session_valid(session) or not 1<=repeats<=5 or not 100<=warmup<=5000 or not 100<=measure<=5000:raise ValueError('Invalid campaign parameters')
    return dict(schema=1,session=session,repeats=repeats,warmup_ms=warmup,measure_ms=measure,
        stages=[dict(step=r*9+i,flags=f,run=f'cpu-{session}-s{r*9+i:02d}') for r in range(repeats) for i,f in enumerate(SEQUENCE)])
def prepare(a):
    p=plan(a.session or datetime.datetime.now(datetime.timezone.utc).strftime('c%Y%m%dt%H%M%Sz'),a.repeats,a.warmup_ms,a.measure_ms)
    m=json.loads(a.manifest.read_text());b=json.loads((a.benchmark/'manifest.json').read_text());entry=b['executables']['32'];exe=(a.benchmark/entry['name']).read_bytes()
    if m['app_version']!='07.04' or sha(exe)!=entry['sha256'] or b['workload_schema']!=1:raise ValueError('Expected frozen 07.04 and matching CPU benchmark')
    if any(sha((ROOT/n).read_bytes())!=pinned for n,pinned in b['source_hashes'].items()):raise ValueError('CPU benchmark producer sources changed; rebuild it')
    a.out.mkdir(parents=True,exist_ok=False)
    p.update(app_version=m['app_version'],compiled_code_hash=m['performance_experiments']['compiled_code_hash'],
        package_manifest_sha256=sha(a.manifest.read_bytes()),benchmark_sha256=sha(exe),benchmark_manifest=b,cases=list(CASES),
        architecture=32,driver_sha256=sha(Path(__file__).read_bytes()),step_driver='external; user closes and starts title between steps',physical_validation='pending')
    (a.out/'cpusyncbench32.exe').write_bytes(exe);write_json(a.out/'plan.json',p)
    for s in p['stages']:
        stage=a.out/f'step-{s["step"]:02d}';stage.mkdir()
        (stage/'cpu-sync-experiments.txt').write_bytes(cpu_config(s['flags']))
        (stage/'next.txt').write_bytes(next_config(p,s,f'cpu-sync-benchmark-s{s["step"]:02d}'))
    print('PREPARED',len(p['stages']),'fresh-title runs;',len(CASES)*len(p['stages']),'measured cases; no console changes')
def read_plan(folder):
    p=json.loads((folder/'plan.json').read_text());expected=plan(p['session'],p['repeats'],p['warmup_ms'],p['measure_ms'])
    if p['stages']!=expected['stages'] or p['cases']!=list(CASES) or p['architecture']!=32:raise ValueError('Modified plan')
    if sha((folder/'cpusyncbench32.exe').read_bytes())!=p['benchmark_sha256']:raise ValueError('Modified benchmark')
    return p
def cpu_config(flags):return f'version=1\natomic_lock={bool(flags&1):d}\ndefer_signals={bool(flags&2):d}\npe_fast_sync={bool(flags&4):d}\n'.encode()
def result_directory(receipt):
    value=receipt.get('result_directory','cpu-sync-benchmark')
    if not re.fullmatch(r'cpu-sync-benchmark(?:(?:-s[0-9]{2})(?:-r[0-9]{2})?|-r[0-9]{2})?',value):raise ValueError('Invalid result directory')
    return value
def next_config(p,s,directory='cpu-sync-benchmark'):
    result_directory({'result_directory':directory})
    data=(f'C:\\orbis\\cpusyncbench32.exe\n--cpu-suite\n--session\n{p["session"]}\n--step\n{s["step"]}\n--expected-flags\n{s["flags"]}\n--warmup-ms\n{p["warmup_ms"]}\n--measure-ms\n{p["measure_ms"]}\n').encode()
    if directory!='cpu-sync-benchmark':data+=f'--output-dir\nC:\\orbis\\{directory}\n'.encode()
    return data
def maybe(ftp,path):
    try:return gpu.retrieve(ftp,path,16*1024*1024)
    except ftplib.error_perm:
        # A permission failure is not proof of absence.
        parent,name=path.rsplit('/',1)
        if name in {n.rsplit('/',1)[-1] for n in ftp.nlst(parent)}:raise
        return None
def publish(ftp,path,data):
    tmp=path+'.cpu-bench-stage'
    if maybe(ftp,tmp) is not None:raise ValueError('Previous staging file exists: '+tmp)
    ftp.storbinary('STOR '+tmp,io.BytesIO(data));ftp.sendcmd('SITE CHMOD 644 '+tmp)
    if gpu.retrieve(ftp,tmp)!=data:raise ValueError('Staging verification failed: '+path)
    before=maybe(ftp,path);backup=path+'.cpu-before-'+datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    if before is not None:ftp.rename(path,backup)
    try:
        ftp.rename(tmp,path)
        if gpu.retrieve(ftp,path)!=data:raise ValueError('Final verification failed: '+path)
    except Exception:
        if maybe(ftp,path) is not None:ftp.rename(path,tmp+'.failed')
        if before is not None:ftp.rename(backup,path)
        raise
def native_logs(ftp):
    root=CONTROL+'w303';names=[n for n,f in ftp.mlsd(root) if re.fullmatch(r'run-\d+\.log',n)]
    return root,sorted(names,key=lambda s:int(re.search(r'\d+',s).group()))

def native_benchmark_run(raw,stage):
    # Returning to Explorer retains this step's label. Require the actual EXE
    # launch too, so a desktop boot cannot become the benchmark's evidence.
    lines=raw.splitlines()
    return (any(l.startswith('PWEXPERIMENT version=') and gpu.fields(l).get('run')==stage['run'] for l in lines)
            and any(l.endswith('launch_arg --wine-exe=C:\\orbis\\cpusyncbench32.exe') for l in lines))

def require_missing_results(ftp,p,s,receipt):
    directory='/data/wine-prefix/drive_c/orbis/'+result_directory(receipt)
    list(ftp.mlsd(directory))  # Unreadable directory is not proof of absent data.
    for extension in ('log','csv','done'):
        remote=f'{directory}/{p["session"]}-s{s["step"]:02d}.{extension}'
        if maybe(ftp,remote) is not None:raise ValueError('Existing result preserved; cannot retry: '+remote)

def require_corrupt_csv(ftp,p,s,receipt,folder):
    """Narrow recovery for a stored CSV with NULs, never a failed test case.
    Original remote bytes must match the saved evidence; no data is repaired.
    """
    base=f'{p["session"]}-s{s["step"]:02d}'
    for ext in ('log','csv','done'):
        local=(folder/(base+'.'+ext)).read_bytes()
        remote='/data/wine-prefix/drive_c/orbis/'+result_directory(receipt)+'/'+base+'.'+ext
        if gpu.retrieve(ftp,remote)!=local:raise ValueError('Results changed; preserve/recollect before retry')
    if b'\0' not in (folder/(base+'.csv')).read_bytes():raise ValueError('Retry requires a NUL-corrupted CSV')
    try:validate_step(p,s,folder)
    except csv.Error:pass  # Identity, completion and all case summaries precede CSV parsing.
    else:raise ValueError('CSV did not fail parsing; cannot use corruption retry')
    logs=list(folder.glob('run-*.log'))
    if len(logs)!=1:raise ValueError('Expected one preserved native benchmark log')
    raw=logs[0].read_text(errors='replace')
    if not native_benchmark_run(raw,s) or f'app_version={p["app_version"]} ' not in raw or 'code_hash='+p['compiled_code_hash'] not in raw or 'crash signal=' in raw:raise ValueError('Native identity/crash prevents CSV retry')
    configs=[gpu.fields(l) for l in raw.splitlines() if 'PWCPUSYNC version=1 ' in l]
    if not configs or any(x.get('accepted')!='1' or x.get('flags')!=str(s['flags']) for x in configs):raise ValueError('CPU flags mismatch')
    return {'reason':'stable NUL-corrupted stored CSV; complete/pass summaries, no validated sample set','csv_sha256':sha((folder/(base+'.csv')).read_bytes())}
def arm(a):
    if not a.title_closed:raise ValueError('Close the entire title; pass --title-closed')
    p=read_plan(a.prepared);s=p['stages'][a.step];folder=a.prepared/f'step-{a.step:02d}'
    corrupt=getattr(a,'retry_corrupt_csv',False)
    retry=getattr(a,'retry_missing_results',False) or corrupt;old_arm=None
    if (folder/'collected.json').exists():raise ValueError('Collected step cannot be retried')
    if (folder/'arm.json').exists():
        if not retry:raise ValueError('Step already armed; collect or restore, do not overwrite evidence')
        old_arm=json.loads((folder/'arm.json').read_text())
        if not old_arm.get('complete') or old_arm['step']!=a.step or old_arm['flags']!=s['flags']:raise ValueError('Incomplete/mismatched arm cannot be retried')
        if not corrupt and any(folder.glob(f'{p["session"]}-s{a.step:02d}.*')):raise ValueError('Partial local evidence preserved; inspect before retry')
    elif retry:raise ValueError('No existing arm to retry')
    if a.step:
        if not (a.prepared/f'step-{a.step-1:02d}'/'collected.json').exists():raise ValueError('Collect previous step first')
        validate_step(p,p['stages'][a.step-1],a.prepared/f'step-{a.step-1:02d}')
    ftp=gpu.connect(a)
    try:
        for path in (CONTROL+'next.txt',CONTROL+'next-context.txt',CONTROL+'perf-benchmark/active.txt',CONTROL+'perf-benchmark/request.txt'):
            # Existing campaign directories are created by the Vulkan controller.
            if maybe(ftp,path) is not None:raise ValueError('Pending launch/campaign: '+path)
        root,names=native_logs(ftp)
        latest=gpu.retrieve(ftp,root+'/'+names[-1],16*1024*1024).decode(errors='replace')
        if f'app_version={p["app_version"]} ' not in latest or 'code_hash='+p['compiled_code_hash'] not in latest:raise ValueError('Install/start/close matching 07.04 first')
        attempt=int(old_arm.get('retry',0))+1 if old_arm else 0
        if attempt>99:raise ValueError('Retry limit')
        directory=f'cpu-sync-benchmark-s{a.step:02d}'+(f'-r{attempt:02d}' if old_arm else '')
        corruption=None
        if old_arm:
            if corrupt:corruption=require_corrupt_csv(ftp,p,s,old_arm,folder)
            else:require_missing_results(ftp,p,s,old_arm)
        saved_path=a.prepared/'saved-controls.json'
        current={n:maybe(ftp,CONTROL+n) for n in CONFIGS}
        if not saved_path.exists():write_json(saved_path,{n:None if v is None else v.hex() for n,v in current.items()})
        elif a.step or old_arm:
            previous=old_arm or json.loads((a.prepared/f'step-{a.step-1:02d}'/'arm.json').read_text())
            if any(sha(v or b'')!=previous['control_sha256'][n] for n,v in current.items()):raise ValueError('Controls changed externally; preserve and inspect before next step')
        else:
            saved=json.loads(saved_path.read_text())
            if any(current[n]!=(None if v is None else bytes.fromhex(v)) for n,v in saved.items()):raise ValueError('Controls changed after initial snapshot')
        core=current['perf-experiments.txt']
        if core is None or b'\0' in core:raise ValueError('Missing/invalid GPU control')
        text=core.decode('ascii');rows=gpu.fields(text.replace('\n',' '))
        if rows.get('limit')!='off' or rows.get('fg')!='0' or rows.get('trace')!='1':raise ValueError('Campaign requires trace=1, limit=off, fg=0')
        if len(re.findall(r'^run=.*$',text,re.M))!=1:raise ValueError('Expected exactly one run label')
        controls={'cpu-sync-experiments.txt':cpu_config(s['flags']),'cpu-profile.txt':b'cpusyncbench32.exe\n','cpu-detail.txt':b'0\n',
            'perf-experiments.txt':re.sub(r'^run=.*$',lambda _: 'run='+s['run'],text,flags=re.M).encode()}
        exe=(a.prepared/'cpusyncbench32.exe').read_bytes();remote='/data/wine-prefix/drive_c/orbis/cpusyncbench32.exe'
        existing=maybe(ftp,remote)
        if existing!=exe:publish(ftp,remote,exe)
        if any(rows.get(n) not in ('0','1') for n in gpu.FLAGS):raise ValueError('Invalid GPU flags')
        gpu_flags=sum(1<<i for i,n in enumerate(gpu.FLAGS) if rows[n]=='1')
        receipt=dict(step=a.step,flags=s['flags'],gpu_flags=gpu_flags,before={n:None if v is None else v.hex() for n,v in current.items()},controls={n:v.hex() for n,v in controls.items()},control_sha256={n:sha(v) for n,v in controls.items()},published=[],complete=False,result_directory=directory,retry=attempt)
        if old_arm:
            # Preserve the first attempt; new native evidence must be newer than
            # this snapshot, so the failed launch cannot be mistaken for retry.
            archive=folder/f'attempt-{attempt-1:02d}';archive.mkdir(exist_ok=False)
            (archive/'arm.json').write_bytes((folder/'arm.json').read_bytes())
            receipt['native_log_floor']=int(re.search(r'\d+',names[-1]).group())
            if corrupt:
                assert archive.resolve().is_relative_to(folder.resolve())
                for entry in list(folder.iterdir()):
                    if entry.is_file() and (entry.name.startswith(f'{p["session"]}-s{a.step:02d}.') or re.fullmatch(r'run-\d+\.log',entry.name)):
                        entry.rename(archive/entry.name)
                if (folder/'auxiliary-native').exists():(folder/'auxiliary-native').rename(archive/'auxiliary-native')
                write_json(archive/'corruption.json',corruption)
                receipt['retry_reason']='stored_csv_corruption'
            else:write_json(archive/'missing-results.json',dict(verified_missing=True,files=['log','csv','done'],native_log_floor=receipt['native_log_floor']))
        write_json(folder/'arm.json',receipt)
        for n,v in controls.items():publish(ftp,CONTROL+n,v);receipt['published'].append(n);write_json(folder/'arm.json',receipt)
        request=next_config(p,s,directory);publish(ftp,CONTROL+'next.txt',request);receipt['launch_request_sha256']=sha(request);receipt['complete']=True;write_json(folder/'arm.json',receipt)
        print('ARMED step',a.step,'flags',s['flags'],'start OrbisDesk once; close title completely after it returns to desktop')
    finally:ftp.close()
def validate_step(p,s,folder,require_native=True,allow_short_measurement=False):
    base=f'{p["session"]}-s{s["step"]:02d}';expected=f'session={p["session"]}\nstep={s["step"]}\nflags={s["flags"]}\nreference=0\nstatus=pass\n'
    if (folder/(base+'.done')).read_text()!=expected:raise ValueError('Missing/invalid successful completion marker')
    lines=(folder/(base+'.log')).read_text().splitlines();head=gpu.fields(lines[0]);want=dict(schema='1',session=p['session'],step=str(s['step']),flags=str(s['flags']),actual=str(s['flags']),arch='32',reference='0',run=s['run'],warmup_ms=str(p['warmup_ms']),measure_ms=str(p['measure_ms']))
    if any(head.get(k)!=v for k,v in want.items()) or int(head.get('qpf','0'))<=0 or lines[-1]!='status=pass' or 'correctness_abandon=pass' not in lines:raise ValueError('Benchmark identity/correctness mismatch')
    summaries=[gpu.fields(l) for l in lines if l.startswith('case=')]
    if [r['case'] for r in summaries]!=list(CASES) or any(r.get('status')!='pass' for r in summaries):raise ValueError('Incomplete/failed workload set')
    with (folder/(base+'.csv')).open(newline='') as f:samples=list(csv.DictReader(f))
    result={}
    for summary in summaries:
        name=summary['case'];rows=[r for r in samples if r['case']==name];workers=int(summary['workers']);values=[]
        case_index=CASES.index(name);expected_workers=1 if case_index<14 else (2,4,6)[(case_index-14)%3];elapsed=float(summary['elapsed_ms'])
        if workers!=expected_workers or not math.isfinite(elapsed) or elapsed<=0 or (elapsed<p['measure_ms'] and not allow_short_measurement) or len(rows)!=int(summary['samples']) or int(summary['operations'])!=len(rows)*256:raise ValueError('Truncated work/timing: '+name)
        for worker in range(workers):
            part=[r for r in rows if int(r['worker'])==worker]
            if not part or [int(r['sample']) for r in part]!=list(range(len(part))):raise ValueError('Missing/duplicate worker samples')
        if any(int(r['worker']) not in range(workers) or int(r['operations'])!=256 for r in rows):raise ValueError('Invalid worker/work count')
        for row in rows:
            v=float(row['batch_us'])
            if not math.isfinite(v) or v<=0:raise ValueError('Invalid timing')
            values.append(v)
        values.sort();count=len(values)
        result[name]=dict(samples=count,workers=workers,elapsed_ms=elapsed,measurement_complete=elapsed>=p['measure_ms'],mean_us_per_operation=statistics.mean(values)/256,
            p50_batch_us=values[math.ceil(count*.5)-1],p95_batch_us=values[math.ceil(count*.95)-1],p99_batch_us=values[math.ceil(count*.99)-1],max_batch_us=values[-1],
            operations_per_second=len(rows)*256*1000/float(summary['elapsed_ms']))
    if len(samples)!=sum(r['samples'] for r in result.values()):raise ValueError('Unknown cases in CSV')
    exercised=None
    if require_native:
        receipt=json.loads((folder/'arm.json').read_text())
        if not receipt['complete'] or receipt['step']!=s['step'] or receipt['flags']!=s['flags']:raise ValueError('Incomplete/mismatched arm receipt')
        logs=list(folder.glob('run-*.log'))
        if len(logs)!=1:raise ValueError('Expected exactly one native run')
        if int(re.search(r'\d+',logs[0].name).group())<=receipt.get('native_log_floor',-1):raise ValueError('Native log precedes this retry')
        raw=logs[0].read_text(errors='replace')
        if not native_benchmark_run(raw,s):raise ValueError('Native log did not launch this benchmark step')
        if f'app_version={p["app_version"]} ' not in raw or 'code_hash='+p['compiled_code_hash'] not in raw or 'crash signal=' in raw:raise ValueError('Native build/crash mismatch')
        configs=[gpu.fields(l) for l in raw.splitlines() if 'PWCPUSYNC version=1 ' in l]
        if not configs or any(r.get('accepted')!='1' or r.get('flags')!=str(s['flags']) for r in configs):raise ValueError('Actual native CPU flags mismatch')
        gates=[gpu.fields(l) for l in raw.splitlines() if 'PWCPUSYNC pe_gate ' in l]
        if not any(r.get('effective_env')==str(s['flags']) and r.get('scope')=='native_direct_pe32_only' for r in gates):raise ValueError('Direct PE32 gate not confirmed')
        gpu_rows=[gpu.fields(l) for l in raw.splitlines() if 'PWEXPERIMENT version=' in l and 'run='+s['run']+' ' in l]
        if not gpu_rows or any(r.get('limit')!='0' or r.get('fg')!='0' or r.get('trace')!='1' or r.get('flags')!=str(receipt['gpu_flags']) for r in gpu_rows):raise ValueError('Actual GPU flags/pacing/run mismatch')
        counters=[gpu.fields(l) for l in raw.splitlines() if l.startswith('PWPEFAST version=1 ')]
        exercised=any(int(r.get('hits','0'))>0 for r in counters) if s['flags']==7 else None
    return dict(step=s['step'],flags=s['flags'],cases=result,pe_hits_observed=exercised,gpu_flags=receipt['gpu_flags'] if require_native else None,
        scope='synchronization microbenchmark; batch latency, not frame times or game FPS')
def collect(a):
    p=read_plan(a.prepared);s=p['stages'][a.step];folder=a.prepared/f'step-{a.step:02d}';base=f'{p["session"]}-s{a.step:02d}'
    if (folder/'collected.json').exists():raise ValueError('Already collected; preserve evidence')
    receipt=json.loads((folder/'arm.json').read_text());directory=result_directory(receipt)
    ftp=gpu.connect(a)
    try:
        # A feedback message may arrive while the last cases are still flushing.
        # Read/validate completion before taking any local result snapshot.
        expected=f'session={p["session"]}\nstep={s["step"]}\nflags={s["flags"]}\nreference=0\nstatus=pass\n'
        marker=gpu.retrieve(ftp,'/data/wine-prefix/drive_c/orbis/'+directory+'/'+base+'.done',4096)
        if marker.decode('ascii').replace('\r\n','\n')!=expected:raise ValueError('Invalid completion marker; results not collected')
        for ext in ('done','log','csv'):
            path=folder/(base+'.'+ext)
            if path.exists():raise ValueError('Partial collection exists; inspect without overwriting')
            path.write_bytes(marker if ext=='done' else gpu.retrieve(ftp,'/data/wine-prefix/drive_c/orbis/'+directory+'/'+path.name))
        root,names=native_logs(ftp);matched=[]
        for name in names[-a.max_logs:]:
            if int(re.search(r'\d+',name).group())<=receipt.get('native_log_floor',-1):continue
            data=gpu.retrieve(ftp,root+'/'+name,16*1024*1024)
            if ('run='+s['run']+' ').encode() in data:
                if native_benchmark_run(data.decode(errors='replace'),s):matched.append((name,data))
                else:
                    auxiliary=folder/'auxiliary-native';auxiliary.mkdir(exist_ok=True);(auxiliary/name).write_bytes(data)
        if len(matched)!=1:raise ValueError('Expected one matching native log')
        for name,data in matched:(folder/name).write_bytes(data)
    finally:ftp.close()
    result=validate_step(p,s,folder);result['sha256']={str(f.relative_to(folder)):sha(f.read_bytes()) for f in folder.rglob('*') if f.is_file() and f.suffix in ('.log','.csv','.done')}
    result['collector_sha256']=sha(Path(__file__).read_bytes())
    write_json(folder/'collected.json',result);print('COLLECTED step',a.step,'PE hits observed:',result['pe_hits_observed'])
def analyse(a):
    p=read_plan(a.prepared);rows=[validate_step(p,s,a.prepared/f'step-{s["step"]:02d}') for s in p['stages']];comparisons=[]
    if len({r['gpu_flags'] for r in rows})!=1:raise ValueError('GPU settings changed across CPU campaign')
    for i in range(0,len(rows),3):
        before,on,after=rows[i:i+3]
        for name in CASES:
            x=before['cases'][name]['mean_us_per_operation'];y=after['cases'][name]['mean_us_per_operation'];baseline=(x+y)/2
            comparisons.append(dict(case=name,steps=[i,i+1,i+2],baseline_flags=before['flags'],candidate_flags=on['flags'],
                latency_change_pct=(on['cases'][name]['mean_us_per_operation']/baseline-1)*100,baseline_drift_pct=(y/x-1)*100,
                stable_within_10pct=abs(y/x-1)<=.1,pe_exercised=on['pe_hits_observed'] if on['flags']==7 else None))
    summary=[]
    for base,candidate in ((0,1),(1,3),(3,7)):
        for name in CASES:
            group=[r for r in comparisons if r['case']==name and r['baseline_flags']==base and r['candidate_flags']==candidate]
            summary.append(dict(case=name,baseline_flags=base,candidate_flags=candidate,repetitions=len(group),median_latency_change_pct=statistics.median(r['latency_change_pct'] for r in group),
                eligible_for_interpretation=all(r['stable_within_10pct'] and (candidate!=7 or r['pe_exercised']) for r in group)))
    write_json(a.out,dict(schema=1,session=p['session'],rows=rows,comparisons=comparisons,summary=summary,
        limits=['Host references cannot validate PS4 flags.','PE hits are per stage, not per case; missing hits leave PE conclusions unvalidated.',
                'Quantiles describe 256-operation batches. They are not frame-time or per-operation tail percentiles.','Signal-delivery safety is covered separately by native host tests; this suite measures guest-visible synchronization.']))
    print('ANALYSED',a.out)
def restore(a):
    if not a.title_closed:raise ValueError('Close entire title first; pass --title-closed')
    read_plan(a.prepared);saved=json.loads((a.prepared/'saved-controls.json').read_text());arms=sorted(a.prepared.glob('step-*/arm.json'))
    if not arms:raise ValueError('No armed step')
    last=json.loads(arms[-1].read_text());ftp=gpu.connect(a)
    try:
        # Preserve any later user/external edits. No blind rollback.
        for n,value in saved.items():
            current=maybe(ftp,CONTROL+n);original=None if value is None else bytes.fromhex(value)
            if current==original:continue
            before=None if last['before'][n] is None else bytes.fromhex(last['before'][n])
            if sha(current or b'')!=last['control_sha256'][n] and current!=before:raise ValueError('External edit preserved: '+n)
            if original is None:ftp.delete(CONTROL+n)
            else:publish(ftp,CONTROL+n,original)
        pending=maybe(ftp,CONTROL+'next.txt')
        if pending is not None:
            p=read_plan(a.prepared)
            if pending!=next_config(p,p['stages'][last['step']],result_directory(last)):raise ValueError('External pending launch preserved')
            ftp.delete(CONTROL+'next.txt')
        write_json(a.prepared/'restored.json',dict(restored=True,title_closed=True))
    finally:ftp.close()
    print('RESTORED original control bytes/presence')
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    prep=sub.add_parser('prepare');prep.add_argument('--out',type=Path,required=True);prep.add_argument('--manifest',type=Path,required=True);prep.add_argument('--benchmark',type=Path,default=ROOT/'out/cpu-syncbench');prep.add_argument('--session');prep.add_argument('--repeats',type=int,default=3);prep.add_argument('--warmup-ms',type=int,default=250);prep.add_argument('--measure-ms',type=int,default=1000)
    for command in ('arm-step','collect-step','restore'):
        cmd=sub.add_parser(command);cmd.add_argument('--prepared',type=Path,required=True);cmd.add_argument('--host',required=True);cmd.add_argument('--port',type=int,default=2121)
        if command!='restore':cmd.add_argument('--step',type=int,choices=range(45),required=True)
        if command!='collect-step':cmd.add_argument('--title-closed',action='store_true')
        else:cmd.add_argument('--max-logs',type=int,default=8)
        if command=='arm-step':
            retry=cmd.add_mutually_exclusive_group()
            retry.add_argument('--retry-missing-results',action='store_true',help='Retry only when all three remote results are absent, preserving the previous receipt')
            retry.add_argument('--retry-corrupt-csv',action='store_true',help='Retry only a stable NUL-corrupted CSV with matching complete/pass evidence; archive originals without repairing samples')
    ana=sub.add_parser('analyse');ana.add_argument('--prepared',type=Path,required=True);ana.add_argument('--out',type=Path,required=True)
    a=p.parse_args();{'prepare':prepare,'arm-step':arm,'collect-step':collect,'analyse':analyse,'restore':restore}[a.command](a)
if __name__=='__main__':main()
