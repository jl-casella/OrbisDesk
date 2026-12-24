#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare/arm the opt-in A/B/A benchmark, collect it once finished, or analyse saved evidence."""
import argparse,csv,datetime,ftplib,hashlib,io,json,math,re,statistics as standard_statistics
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CASES=('submit','copy','update','upload','wait')
FLAGS=('submit_batch','copy_coalesce','stream_updates','upload_onion','wait_spin')
def sha(data):return hashlib.sha256(data).hexdigest()
def session_valid(value):return bool(re.fullmatch(r'[a-z0-9-]{1,24}',value))
def plan(session,warmup,measure,suite='all',repeats=1):
    if not session_valid(session) or not 100<=warmup<=30000 or not 100<=measure<=60000:raise ValueError('Invalid session or timing')
    if suite not in ('all','copy-onion') or not 1<=repeats<=5:raise ValueError('Invalid suite or repeat count')
    stages=[]
    for repeat in range(repeats):
        for case_index in (range(5) if suite=='all' else (1,3)):
            for part in range(3):
                step=len(stages)
                stages.append({'step':step,'case':CASES[case_index],'flags':1<<case_index if part==1 else 0,'run':f'bench-{session}-s{step:02d}'})
    return {'schema':2,'session':session,'warmup_ms':warmup,'measure_ms':measure,'suite':suite,'repeats':repeats,'stages':stages}
def prepare(args):
    session=args.session or datetime.datetime.now(datetime.timezone.utc).strftime('b%Y%m%dt%H%M%Sz')
    result=plan(session,args.warmup_ms,args.measure_ms,args.suite,args.repeats)
    manifest=json.loads(args.manifest.read_text())
    if 'performance_benchmark' not in manifest:raise ValueError('Package manifest has no benchmark producer')
    controller_schema=manifest['performance_benchmark'].get('controller_schema',1)
    if controller_schema<2 and (args.suite!='all' or args.repeats!=1):raise ValueError('Selected suite/repeats require controller schema 2')
    result.update(app_version=manifest['app_version'],compiled_code_hash=manifest['performance_experiments']['compiled_code_hash'],
                  workload_schema=manifest['performance_benchmark'].get('workload_schema',1),
                  benchmark_sha256=manifest['runtime_files']['wine-prefix/drive_c/orbis/perfbench64.exe']['sha256'],
                  producer=manifest['performance_benchmark'],package_manifest_sha256=sha(args.manifest.read_bytes()))
    args.out.mkdir(parents=True,exist_ok=False)
    request=f'session={session}\nwarmup_ms={args.warmup_ms}\nmeasure_ms={args.measure_ms}\n'.encode()
    if controller_schema>=2:request+=f'suite={args.suite}\nrepeats={args.repeats}\n'.encode()
    (args.out/'request.txt').write_bytes(request);result['request_sha256']=sha(request)
    (args.out/'plan.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PREPARED',args.out,'stages='+str(len(result['stages'])),'no console changes')
def connect(args):
    ftp=ftplib.FTP();ftp.connect(args.host,args.port,timeout=30);ftp.login();ftp.set_pasv(True);return ftp
def retrieve(ftp,path,limit=64*1024*1024):
    chunks=[];total=0
    def take(data):
        nonlocal total
        total+=len(data)
        if total>limit:raise ValueError('Remote file exceeds bound: '+path)
        chunks.append(data)
    ftp.retrbinary('RETR '+path,take,blocksize=1<<20);return b''.join(chunks)
def read_plan(folder):
    p=json.loads((folder/'plan.json').read_text());expected=plan(p['session'],p['warmup_ms'],p['measure_ms'],p.get('suite','all'),p.get('repeats',1))
    if p['stages']!=expected['stages']:raise ValueError('Plan stages were modified')
    return p
def arm(args):
    if not args.title_closed:raise ValueError('Close OrbisDesk completely and pass --title-closed before arming')
    p=read_plan(args.prepared);request=(args.prepared/'request.txt').read_bytes()
    if sha(request)!=p['request_sha256']:raise ValueError('Request hash mismatch')
    ftp=connect(args)
    try:
        # Installation/transfer alone cannot prove the matching title is running.
        names=[n for n,f in ftp.mlsd('/data/orbisdesk/w303') if re.fullmatch(r'run-\d+\.log',n)]
        latest=max(names,key=lambda n:int(re.search(r'\d+',n).group()))
        log=retrieve(ftp,'/data/orbisdesk/w303/'+latest,10*1024*1024)
        if ('app_version='+p['app_version']+' ').encode() not in log or ('code_hash='+p['compiled_code_hash']).encode() not in log:
            raise ValueError('Latest console log is not the matching benchmark build; install, start once and close it first')
        executable=retrieve(ftp,'/data/wine-prefix/drive_c/orbis/perfbench64.exe',4*1024*1024)
        if sha(executable)!=p['benchmark_sha256']:raise ValueError('Console benchmark EXE differs from package manifest')
        state='/data/orbisdesk/perf-benchmark'
        try:ftp.mkd(state)
        except ftplib.error_perm:ftp.cwd(state);ftp.cwd('/')
        names={n for n,f in ftp.mlsd(state)}
        if 'active.txt' in names or 'request.txt' in names or p['session']+'-request.txt' in names:raise ValueError('Campaign already armed/active or session reused')
        if 'next.txt' in {n for n,f in ftp.mlsd('/data/orbisdesk')}:raise ValueError('Another program has a pending launch')
        remote=state+'/request.txt';temporary=state+'/request-'+p['session']+'.stage'
        ftp.storbinary('STOR '+temporary,io.BytesIO(request));ftp.sendcmd('SITE CHMOD 644 '+temporary)
        if retrieve(ftp,temporary,4096)!=request:raise ValueError('Request staging read-back mismatch')
        ftp.rename(temporary,remote)
        if retrieve(ftp,remote,4096)!=request:raise ValueError('Request final read-back mismatch')
        receipt={'host':args.host,'port':args.port,'session':p['session'],'request_sha256':sha(request),'verified':True,
                 'latest_console_log':latest,'started':False,'config_changed':False,'next_action':'Start OrbisDesk normally once'}
        (args.prepared/'arm-receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
        print('ARMED',p['session'],'start OrbisDesk once; it will restart between stages')
    finally:ftp.close()
def collect(args):
    p=read_plan(args.prepared);session=p['session'];args.out.mkdir(parents=True,exist_ok=False)
    (args.out/'plan.json').write_bytes((args.prepared/'plan.json').read_bytes())
    record={'host':args.host,'session':session,'files':{},'complete':False};ftp=connect(args)
    def save(remote,local):
        data=retrieve(ftp,remote);target=args.out/local;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
        record['files'][remote]={'local':local,'bytes':len(data),'sha256':sha(data)};return data
    try:
        result_root='/data/wine-prefix/drive_c/orbis/perf-benchmark'
        for name,f in ftp.mlsd(result_root):
            if f.get('type')=='file' and re.fullmatch(re.escape(session)+r'-s\d{2}(?:-(?:submit|copy|update|upload|wait))?\.(?:csv|log|done)',name):save(result_root+'/'+name,'results/'+name)
        root='/data/orbisdesk/w303';rows=list(ftp.mlsd(root));names=sorted([n for n,f in rows if re.fullmatch(r'run-\d+\.log',n)],key=lambda n:int(re.search(r'\d+',n).group()))
        for name in names[-(args.max_logs or len(p['stages'])+4):]:
            data=retrieve(ftp,root+'/'+name,10*1024*1024)
            if ('run=bench-'+session+'-s').encode() in data:
                target=args.out/'native'/name;target.parent.mkdir(exist_ok=True);target.write_bytes(data)
                record['files'][root+'/'+name]={'local':'native/'+name,'bytes':len(data),'sha256':sha(data)}
        for name,f in ftp.mlsd('/data/orbisdesk/perf-benchmark'):
            if name.startswith(session+'-') and name.endswith('.txt'):save('/data/orbisdesk/perf-benchmark/'+name,'controller/'+name)
        save('/data/orbisdesk/perf-experiments.txt','console-control.txt')
        record['complete']=True
    finally:
        ftp.close();(args.out/'collection.json').write_text(json.dumps(record,indent=2)+'\n')
    print('COLLECTED',args.out,'call analyse for validation')
def fields(line):return dict(re.findall(r'(\w+)=([^\s]+)',line))
def statistics(values):
    if not values:raise ValueError('No samples')
    if any(not math.isfinite(v) or v<0 for v in values):raise ValueError('Invalid timing sample')
    ordered=sorted(values);n=len(ordered)
    return {'mean_ms':sum(values)/n,'p50_ms':ordered[math.ceil(n*.5)-1],'p95_ms':ordered[math.ceil(n*.95)-1],
            'p99_ms':ordered[math.ceil(n*.99)-1],'max_ms':ordered[-1],
            **{f'over_{ms}ms':sum(v>=ms for v in values) for ms in (34,50,100,250)}}
def analyse(folder):
    p=read_plan(folder);rows=[];hashes={};native=list((folder/'native').glob('run-*.log')) if (folder/'native').is_dir() else []
    identities=set()
    for stage in p['stages']:
        base=f'{p["session"]}-s{stage["step"]:02d}';log=folder/'results'/(base+'.log');done=folder/'results'/(base+'.done');csvfile=folder/'results'/(base+'-'+stage['case']+'.csv')
        expected=f'session={p["session"]}\nstep={stage["step"]}\nflags={stage["flags"]}\ncase={stage["case"]}\nstatus=pass\n'
        if done.read_text()!=expected:raise ValueError('Invalid completion marker: '+str(done))
        text=log.read_text();first=fields(text.splitlines()[0]);summary=[fields(line) for line in text.splitlines() if line.startswith('case='+stage['case']+' status=pass ')]
        if first.get('schema')!=str(p.get('workload_schema',1)):raise ValueError('Workload schema mismatch')
        if p.get('workload_schema',1)>=2 and (first.get('upload_source')!='cpu_heap' or first.get('upload_pattern')!='indexed-v1'):raise ValueError('Corrected CPU heap/indexed payload was not used')
        if first.get('session')!=p['session'] or first.get('step')!=str(stage['step']) or first.get('case')!=stage['case'] or first.get('expected_flags')!=str(stage['flags']) or len(summary)!=1 or not text.endswith('status=pass cancelled=0 failed=0\n'):raise ValueError('Case log identity or completion mismatch')
        with csvfile.open(newline='') as stream:samples=list(csv.DictReader(stream))
        if not samples or len(samples)!=int(summary[0]['samples']):raise ValueError('Sample count mismatch')
        if any(int(row['frame'])!=i for i,row in enumerate(samples)):raise ValueError('Nonconsecutive sample index')
        if float(summary[0]['measurement_elapsed_ms'])<p['measure_ms']:raise ValueError('Measurement ended early')
        for path in (log,done,csvfile):hashes[str(path.relative_to(folder))]=sha(path.read_bytes())
        matched=[]
        for path in native:
            raw=path.read_text(errors='replace')
            requested=[fields(line) for line in raw.splitlines() if line.startswith('PWEXPERIMENT version=') and f'run={stage["run"]} ' in line]
            backend=[fields(line) for line in raw.splitlines() if line.startswith('PWEXPBACKEND version=') and f'run={stage["run"]} ' in line]
            if requested and backend:
                if any(r.get('flags')!=str(stage['flags']) or r.get('limit')!='0' or r.get('fg')!='0' for r in requested):raise ValueError('Actual pacing/config mismatch')
                if any(r.get('flags')!=str(stage['flags']) or r.get('code_hash')!=p['compiled_code_hash'] for r in backend):raise ValueError('Backend flags/code mismatch')
                if 'crash signal=' in raw:raise ValueError('Native crash recorded for '+stage['run'])
                if 'app_version='+p['app_version']+' ' not in raw:raise ValueError('Native build marker mismatch')
                identities.update((r.get('source_rev'),r.get('code_hash')) for r in backend)
                matched.append(str(path.relative_to(folder)));hashes[matched[-1]]=sha(path.read_bytes())
        if len(matched)!=1:raise ValueError('Expected one matching native log for '+stage['run'])
        cpu=statistics([float(row['cpu_iteration_ms']) for row in samples]);gpu_samples=[float(row['gpu_span_ms']) for row in samples]
        gpu=None if all(v==-1 for v in gpu_samples) else statistics(gpu_samples)
        rows.append({**stage,'samples':len(samples),'cpu':cpu,'gpu':gpu,'cpu_upload':statistics([float(row['cpu_upload_ms']) for row in samples]),
                     'present_fps':float(summary[0]['present_fps']),'native_logs':matched,'result_log':str(log.relative_to(folder)),
                     'presentation':[line for line in text.splitlines() if line.startswith('device=')]})
    if len(identities)!=1:raise ValueError('Campaign mixed compiled identities')
    comparisons=[]
    for i in range(0,len(rows),3):
        before,on,after=rows[i:i+3];case=before['case'];case_index=CASES.index(case)
        if on['case']!=case or after['case']!=case:raise ValueError('Mixed workloads within A/B/A')
        a=before['cpu']['mean_ms'];b=after['cpu']['mean_ms'];baseline=(a+b)/2
        if not before['presentation'] or before['presentation']!=on['presentation'] or before['presentation']!=after['presentation']:
            raise ValueError('Device, extent or presentation mode changed within '+case+' A/B/A')
        comparisons.append({'case':case,'flag':FLAGS[case_index],'repetition':i//(6 if p.get('suite')=='copy-onion' else 15)+1,
                            'steps':[before['step'],on['step'],after['step']],'mean_latency_change_pct':(on['cpu']['mean_ms']/baseline-1)*100,
                            'baseline_drift_pct':(b/a-1)*100,'baseline_stable_within_10pct':abs(b/a-1)<=.10,
                            'interpretation':'Microbenchmark only; each comparison is one A/B/A triplet, not game-performance acceptance'})
    repeated=[]
    for case in dict.fromkeys(row['case'] for row in rows):
        comparisons_for_case=[c for c in comparisons if c['case']==case];changes=[c['mean_latency_change_pct'] for c in comparisons_for_case]
        repeated.append({'case':case,'repetitions':len(changes),'mean_latency_changes_pct':changes,'median_latency_change_pct':standard_statistics.median(changes),
                         'all_same_direction':all(v<0 for v in changes) or all(v>0 for v in changes),
                         'max_absolute_baseline_drift_pct':max(abs(c['baseline_drift_pct']) for c in comparisons_for_case)})
    return {'schema':2,'session':p['session'],'status':'complete_validated','workload_schema':p.get('workload_schema',1),
            'rows':rows,'comparisons':comparisons,'repeated_comparisons':repeated,'sha256':hashes,
            'limits':['CPU samples are work-iteration latency including present enqueue and fence completion, not display scanout.',
                      'Present FPS includes query retrieval, message pumping and progress title updates; GPU span uses native timestamp support when available.',
                      'A successful readback verifies one MiB after warmup and measurement; work per iteration is fixed by the fixture.',
                      'Native experiment counters and supported memory/present modes still need inspection to establish that each target path was exercised.']}
def main():
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='command',required=True)
    prep=sub.add_parser('prepare');prep.add_argument('--out',type=Path,required=True);prep.add_argument('--session');prep.add_argument('--warmup-ms',type=int,default=2000);prep.add_argument('--measure-ms',type=int,default=8000);prep.add_argument('--manifest',type=Path,default=ROOT/'out/wine-hardware-w303/manifest.json')
    prep.add_argument('--suite',choices=('all','copy-onion'),default='all');prep.add_argument('--repeats',type=int,choices=range(1,6),default=1)
    for name in ('arm','collect'):
        cmd=sub.add_parser(name);cmd.add_argument('--prepared',type=Path,required=True);cmd.add_argument('--host',required=True);cmd.add_argument('--port',type=int,default=2121)
        if name=='arm':cmd.add_argument('--title-closed',action='store_true')
        else:cmd.add_argument('--out',type=Path,required=True);cmd.add_argument('--max-logs',type=int,choices=range(15,201))
    ana=sub.add_parser('analyse');ana.add_argument('folder',type=Path);ana.add_argument('--out',type=Path)
    args=parser.parse_args()
    if args.command=='prepare':prepare(args)
    elif args.command=='arm':arm(args)
    elif args.command=='collect':collect(args)
    else:
        result=analyse(args.folder);text=json.dumps(result,indent=2)+'\n'
        if args.out:args.out.write_text(text)
        else:print(text,end='')
if __name__=='__main__':main()
