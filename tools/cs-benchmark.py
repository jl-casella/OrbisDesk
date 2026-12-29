#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Automatic PE/CS combination campaign; arm once, collect once after desktop feedback."""
import argparse,csv,datetime,ftplib,hashlib,importlib.util,json,math,re,statistics
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def module(name,file):
    spec=importlib.util.spec_from_file_location(name,ROOT/'tools'/file);m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
gpu=module('gpu_bench','perf-benchmark.py');cpu=module('cpu_bench','cpu-sync-benchmark.py')
STATE='/data/orbisdesk/cs-benchmark';RESULT='/data/wine-prefix/drive_c/orbis/cs-benchmark'
def sha(data):return hashlib.sha256(data).hexdigest()
def write(path,value):path.write_text(json.dumps(value,indent=2)+'\n')
def stages(session,repeats):
    if repeats not in (1,2,3):raise ValueError('Invalid repetition count')
    result=[]
    for i in range(48*repeats):
        group=(i//3)%16;mask=group+1 if i%3==1 and group<15 else 0
        result.append(dict(step=i,flags=mask,trace=(int(i%3==1) if group==15 else 1),cpu_flags=(7 if mask&1 else 3),run=f'cs-{session}-s{i:02d}'))
    return result

def prepare(a):
    m=json.loads(a.manifest.read_text());b=m['cs_experiments']['benchmark'];session=a.session or datetime.datetime.now(datetime.timezone.utc).strftime('c%Y%m%dt%H%M%Sz')
    if not gpu.session_valid(session) or not b or b.get('stages_per_repeat')!=48 or not m['cs_experiments'].get('pe_with_object_lanes'):raise ValueError('Unsupported manifest/session')
    a.out.mkdir(parents=True,exist_ok=False);request=f'session={session}\nrepeats={a.repeats}\n'.encode();(a.out/'request.txt').write_bytes(request)
    identities={}
    for relative in ('wine-prefix/drive_c/orbis/csbench32.exe',
                     'wine-prefix/drive_c/windows/syswow64/d3d9.dll',
                     'wine-prefix/drive_c/windows/syswow64/winevulkan.dll',
                     'wine/lib/wine/x86_64-windows/wow64.dll'):
        identities['/data/'+relative]=m['runtime_files'][relative]['sha256']
    write(a.out/'plan.json',dict(schema=1,session=session,repeats=a.repeats,stages=stages(session,a.repeats),app_version=m['app_version'],compiled_code_hash=m['performance_experiments']['compiled_code_hash'],package_manifest_sha256=sha(a.manifest.read_bytes()),request_sha256=sha(request),runtime_hashes=identities,warmup_ms=100,measure_ms=500,gpu_flags=31,limit=0,fg=0,driver_sha256=sha(Path(__file__).read_bytes())))
    print('PREPARED',48*a.repeats,'automatic stages; no console changes:',a.out)

def plan(folder):
    p=json.loads((folder/'plan.json').read_text());request=(folder/'request.txt').read_bytes()
    if p['schema']!=1 or not gpu.session_valid(p['session']) or p['stages']!=stages(p['session'],p['repeats']) or request!=f'session={p["session"]}\nrepeats={p["repeats"]}\n'.encode() or sha(request)!=p['request_sha256']:raise ValueError('Modified campaign plan/request')
    return p

def names(ftp,path):return {n.rsplit('/',1)[-1] for n,f in ftp.mlsd(path) if f.get('type')=='file'}
def campaign_pending(ftp,path):
    parent,name=path.rsplit('/',1);entries={n.rsplit('/',1)[-1]:f for n,f in ftp.mlsd(parent)}
    if name not in entries:return False
    if entries[name].get('type')!='dir':raise ValueError('Campaign path is not a directory: '+path)
    return bool(names(ftp,path)&{'active.txt','request.txt'})

def mkdir(ftp,path):
    try:ftp.mkd(path)
    except ftplib.error_perm:ftp.cwd(path);ftp.cwd('/')
def arm(a):
    if not a.title_closed:raise ValueError('Entire title must be closed; use --title-closed')
    p=plan(a.prepared);ftp=gpu.connect(a)
    try:
        root='/data/orbisdesk/w303';latest=max((n for n in names(ftp,root) if re.fullmatch(r'run-\d+\.log',n)),key=lambda n:int(re.search(r'\d+',n).group()))
        log=gpu.retrieve(ftp,root+'/'+latest,16*1024*1024)
        if ('app_version='+p['app_version']+' ').encode() not in log or ('code_hash='+p['compiled_code_hash']).encode() not in log:raise ValueError('Install matching build, open once to desktop, close from PS4 before arming')
        for path,digest in p['runtime_hashes'].items():
            if sha(gpu.retrieve(ftp,path))!=digest:raise ValueError('Remote runtime hash mismatch: '+path)
        if 'next.txt' in names(ftp,'/data/orbisdesk'):raise ValueError('Pending user program')
        mkdir(ftp,STATE);mkdir(ftp,RESULT)
        if names(ftp,STATE)&{'active.txt','request.txt',p['session']+'-request.txt'}:raise ValueError('Campaign active, armed, or session reused')
        legacy='/data/orbisdesk/perf-benchmark'
        if campaign_pending(ftp,legacy):raise ValueError('Legacy GPU benchmark pending')
        if campaign_pending(ftp,'/data/orbisdesk/parallel-benchmark'):raise ValueError('Parallel benchmark pending')
        if any(n.startswith(p['session']+'-s') for n in names(ftp,RESULT)):raise ValueError('Existing session results preserved')
        cpu.publish(ftp,STATE+'/request.txt',(a.prepared/'request.txt').read_bytes())
        write(a.prepared/'arm.json',dict(host=a.host,port=a.port,session=p['session'],latest_native_log=latest,title_closed=True,started=False))
        print('ARMED: open OrbisDesk once;',len(p['stages']),'stages restart automatically, then return to desktop')
    finally:ftp.close()
def collect(a):
    p=plan(a.prepared);ftp=gpu.connect(a)
    try:
        # Completion-first: do not take a misleading partial snapshot during a run.
        completed=f'{p["session"]}-complete.txt'
        if completed not in names(ftp,STATE):raise ValueError('Campaign not complete. Inspect active/aborted status before collecting')
        a.out.mkdir(parents=True,exist_ok=False);(a.out/'plan.json').write_bytes((a.prepared/'plan.json').read_bytes());(a.out/'request.txt').write_bytes((a.prepared/'request.txt').read_bytes())
        results=a.out/'results';results.mkdir();native=a.out/'native';native.mkdir();hashes={}
        def save(remote,target):
            data=gpu.retrieve(ftp,remote);target.write_bytes(data);hashes[remote]=dict(local=str(target.relative_to(a.out)),sha256=sha(data),bytes=len(data));return data
        save(STATE+'/'+completed,a.out/completed)
        for stage in p['stages']:
            base=f'{p["session"]}-s{stage["step"]:02d}'
            for ext in ('complete','done','log','csv','graphics.csv'):save(RESULT+'/'+base+'.'+ext,results/(base+'.'+ext))
        root='/data/orbisdesk/w303';logs=sorted((n for n in names(ftp,root) if re.fullmatch(r'run-\d+\.log',n)),key=lambda n:int(re.search(r'\d+',n).group()))
        for name in logs[-(2*len(p['stages'])+16):]:
            data=gpu.retrieve(ftp,root+'/'+name,32*1024*1024)
            if ('run=cs-'+p['session']+'-s').encode() in data:
                (native/name).write_bytes(data);hashes[root+'/'+name]=dict(local='native/'+name,sha256=sha(data),bytes=len(data))
        write(a.out/'collected.json',dict(schema=1,session=p['session'],files=hashes,hardware='PS4 Pro Baikal; firmware 12.50',complete=True))
    finally:ftp.close()
    analyse_folder(a.out);print('COLLECTED AND VALIDATED',a.out)
def metric(values):
    if not values or any(not math.isfinite(x) or x<=0 for x in values):raise ValueError('Invalid graphics timing')
    v=sorted(values);return dict(mean_us=statistics.mean(v),p95_us=v[math.ceil(.95*len(v))-1],p99_us=v[math.ceil(.99*len(v))-1],max_us=max(v),samples=len(v))
def cs_evidence(raw,stage):
    def fields(tag):return [gpu.fields(l) for l in raw.splitlines() if tag in l]
    if not stage['trace']:
        if any(tag in raw for tag in ('PWCSCOPE version=1','PWCSCODEC version=1','PWCSIDENT version=1')):raise ValueError('CS tracing active in quiet control')
        return dict(trace=False)
    identity=fields('PWCSIDENT version=1 ');scopes=fields('PWCSCOPE version=1 ');codec=fields('PWCSCODEC version=1 ')
    if not identity or not any(r.get('phase')=='0' and int(r.get('calls','0'))>0 for r in scopes):raise ValueError('CS identity/execution missing')
    if stage['flags']&2 and not any(r.get('opcode')=='8' and int(r.get('calls','0'))>0 for r in fields('PWCSOP version=1 ')):raise ValueError('Generated codec not exercised')
    if stage['flags']&4 and not any(int(r.get('hits','0'))>0 for r in fields('PWCSFORMAT version=1 ')):raise ValueError('Format cache not exercised')
    if stage['flags']&8 and not any(r.get('reason')=='3' and int(r.get('calls','0'))>0 for r in fields('PWCSFLUSH version=1 ')):raise ValueError('Weak flush hint not exercised')
    return dict(trace=True,identity=identity,scopes=scopes,codec=codec,formats=fields('PWCSFORMAT version=1 '),flush=fields('PWCSFLUSH version=1 '),replay=fields('PWCSREPLAY version=1 '))

def analyse_folder(folder):
    p=plan(folder);all_native=list((folder/'native').glob('run-*.log'));rows=[]
    for stage in p['stages']:
        base=f'{p["session"]}-s{stage["step"]:02d}';root=folder/'results'
        marker=f'schema=1\nsession={p["session"]}\nstep={stage["step"]}\nflags={stage["flags"]}\ncpu_flags={stage["cpu_flags"]}\ntrace={stage["trace"]}\nstatus=pass\n'
        if (root/(base+'.complete')).read_bytes()!=marker.encode():raise ValueError('Invalid durable complete marker')
        # Reuse the strict CPU sample parser with the stage-specific effective mask.
        # Preserve strict timing failures as exclusions; never round up or repair samples.
        result=cpu.validate_step(p,dict(stage,flags=stage['cpu_flags']),root,require_native=False,allow_short_measurement=True)
        graphic=list(csv.DictReader((root/(base+'.graphics.csv')).open(newline='')));graphics={}
        for name,workers in (('d3d9_draw',1),('d3d9_dynamic',1),('d3d9_fanout2',2),('d3d9_formats',1),('d3d9_query_state',1)):
            samples=[r for r in graphic if r['case']==name]
            if len(samples)!=48*workers:raise ValueError('Incomplete graphics samples')
            for worker in range(workers):
                part=[r for r in samples if int(r['worker'])==worker]
                if [int(r['sample']) for r in part]!=list(range(48)) or any(int(r['draws'])!=256 for r in part):raise ValueError('Graphics fixed work changed')
            if any(float(r['complete_us'])<float(r['enqueue_us']) for r in samples):raise ValueError('Completion precedes enqueue')
            for key in ('enqueue_us','complete_us'):graphics[name+'/'+key]=metric([float(r[key]) for r in samples])
        if len(graphic)!=288:raise ValueError('Unknown graphics rows')
        matched=[]
        for path in all_native:
            raw=path.read_text(errors='replace')
            if f'run={stage["run"]} ' in raw and any(l.endswith('launch_arg --wine-exe=C:\\orbis\\csbench32.exe') for l in raw.splitlines()):matched.append((path,raw))
        if len(matched)!=1:raise ValueError('Expected exactly one benchmark native log for '+base)
        path,raw=matched[0]
        if f'app_version={p["app_version"]} ' not in raw or 'code_hash='+p['compiled_code_hash'] not in raw or 'crash signal=' in raw:raise ValueError('Native identity/crash mismatch')
        def fields(tag):return [gpu.fields(l) for l in raw.splitlines() if tag in l]
        configs=fields('PWPARALLEL version=1 ');cpuconf=fields('PWCPUSYNC version=1 ');gpuconf=fields('PWEXPERIMENT version=')
        if not configs or any(r.get('accepted')!='1' or r.get('flags')!='3' or r.get('cpu_flags')!=str(stage['cpu_flags']) for r in configs):raise ValueError('Parallel flags not applied')
        if not cpuconf or any(r.get('flags')!=str(stage['cpu_flags']) or r.get('accepted')!='1' for r in cpuconf):raise ValueError('CPU baseline changed')
        if not gpuconf or any(r.get('run')!=stage['run'] or r.get('limit')!='0' or r.get('fg')!='0' or r.get('flags') not in ('31','63') for r in gpuconf):raise ValueError('Pacing/GPU flags changed')
        csconf=fields('PWCSCONFIG version=1 ')
        if not csconf or any(r.get('accepted')!='1' or r.get('flags')!=str(stage['flags']>>1) or r.get('trace')!=str(stage['trace']) for r in csconf):raise ValueError('CS flags not applied')
        gates=fields('PWCPUSYNC pe_gate ')
        if not any(r.get('effective_env')==str(stage['cpu_flags']) for r in gates):raise ValueError('Direct PE32 gate not confirmed')
        pe=fields('PWPEFAST version=1 ')
        if stage['flags']&1 and not any(int(r.get('hits','0'))>0 for r in pe):raise ValueError('PE route not exercised')
        trace=cs_evidence(raw,stage)
        rows.append(dict(step=stage['step'],flags=stage['flags'],trace=stage['trace'],cpu=result['cases'],graphics=graphics,native=path.name,evidence=trace))
    comparisons=[]
    for i in range(0,len(p['stages']),3):
        before,on,after=rows[i:i+3]
        for group in ('cpu','graphics'):
            for case in before[group]:
                key='mean_us_per_operation' if group=='cpu' else 'mean_us';x=before[group][case][key];y=after[group][case][key];baseline=(x+y)/2
                complete=group!='cpu' or all(r[group][case]['measurement_complete'] for r in (before,on,after))
                comparisons.append(dict(group=group,case=case,flags=on['flags'],trace_cost=(i//3)%16==15,steps=[i,i+1,i+2],change_pct=(on[group][case][key]/baseline-1)*100 if complete else None,drift_pct=(y/x-1)*100,stable=abs(y/x-1)<=.1,measurement_complete=complete))
    summary=[]
    for mask in range(16):
        for group,case in sorted({(r['group'],r['case']) for r in comparisons}):
            part=[r for r in comparisons if r['flags']==mask and r['group']==group and r['case']==case]
            valid=[r for r in part if r['measurement_complete']]
            summary.append(dict(flags=mask,group=group,case=case,median_change_pct=statistics.median(r['change_pct'] for r in valid) if valid else None,eligible=all(r['stable'] and r['measurement_complete'] for r in part),repeats=len(part),complete_repeats=len(valid)))
    excluded=[dict(step=r['step'],case=name,elapsed_ms=case['elapsed_ms'],required_ms=p['measure_ms']) for r in rows for name,case in r['cpu'].items() if not case['measurement_complete']]
    write(folder/'analysis.json',dict(schema=1,session=p['session'],rows=rows,comparisons=comparisons,summary=summary,excluded_measurements=excluded,
        analyser_source_sha256={n:sha((ROOT/'tools'/n).read_bytes()) for n in ('cs-benchmark.py','cpu-sync-benchmark.py')},
        limits=['CPU quantiles are 256-operation batch latencies, not frame times.','Short CPU measurements remain failed timing checks and are excluded from their entire A/B/A comparison; raw evidence is unchanged.','D3D9 offscreen completion includes readback, not presentation FPS.','Fan-out timings are per worker, not whole-job throughput.','These results select candidates; repeat the same GTA IV route on this build with new flags off/on before claiming more FPS.']))
def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    prep=sub.add_parser('prepare');prep.add_argument('--manifest',type=Path,required=True);prep.add_argument('--out',type=Path,required=True);prep.add_argument('--session');prep.add_argument('--repeats',type=int,choices=(1,2,3),default=1)
    for command in ('arm','collect'):
        a=sub.add_parser(command);a.add_argument('--prepared',type=Path,required=True);a.add_argument('--host',required=True);a.add_argument('--port',type=int,default=2121)
        if command=='arm':a.add_argument('--title-closed',action='store_true')
        else:a.add_argument('--out',type=Path,required=True)
    ana=sub.add_parser('analyse');ana.add_argument('--folder',type=Path,required=True)
    a=p.parse_args()
    if a.command=='analyse':analyse_folder(a.folder)
    else:{'prepare':prepare,'arm':arm,'collect':collect}[a.command](a)
if __name__=='__main__':main()
