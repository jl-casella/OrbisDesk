#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic evidence tests, not console results. Exercise real plan/validator/FTP transaction."""
import ftplib,importlib.util,json,tempfile
from types import SimpleNamespace
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('cpu_bench',ROOT/'tools/cpu-sync-benchmark.py');b=importlib.util.module_from_spec(spec);spec.loader.exec_module(b)
def reject(fn):
    try:fn()
    except (ValueError,FileNotFoundError):return
    raise AssertionError('Invalid evidence accepted')
def fixture(root):
    p=b.plan('unit-test',1,100,100);p.update(app_version='07.04',compiled_code_hash='abc');s=p['stages'][7];base=f'unit-test-s07'
    done=f'session=unit-test\nstep=7\nflags=7\nreference=0\nstatus=pass\n';(root/(base+'.done')).write_text(done)
    lines=['PWCPUBENCH schema=1 session=unit-test step=7 flags=7 actual=7 arch=32 reference=0 run=cpu-unit-test-s07 warmup_ms=100 measure_ms=100 qpf=1000','correctness_abandon=pass']
    samples=['case,worker,sample,operations,batch_us']
    for i,name in enumerate(b.CASES):
        workers=1 if i<14 else (2,4,6)[(i-14)%3]
        lines.append(f'case={name} status=pass workers={workers} samples={workers*2} operations={workers*512} elapsed_ms=101')
        for j in range(workers):
            for k in range(2):samples.append(f'{name},{j},{k},256,{256+k*256}')
    lines.append('status=pass');(root/(base+'.log')).write_text('\n'.join(lines)+'\n');(root/(base+'.csv')).write_text('\n'.join(samples)+'\n')
    (root/'arm.json').write_text(json.dumps(dict(complete=True,step=7,flags=7,gpu_flags=2)))
    native='W303 app_version=07.04 release=BETA-2\nPWEXPBACKEND version=1 code_hash=abc\nPWCPUSYNC version=1 accepted=1 flags=7\nW303 PWCPUSYNC pe_gate enabled=1 effective_env=7 scope=native_direct_pe32_only\nPWEXPERIMENT version=1 run=cpu-unit-test-s07 flags=2 limit=0 fg=0 trace=1\nPWPEFAST version=1 calls=10 hits=8 fallbacks=2\n'
    native+='W303 launch_arg --wine-exe=C:\\orbis\\cpusyncbench32.exe\n'
    (root/'run-0001.log').write_text(native);return p,s,native
class FTP:
    def __init__(self,fail=False):self.files={'/x/config':b'old'};self.fail=fail
    def storbinary(self,cmd,stream):self.files[cmd[5:]]=stream.read()
    def sendcmd(self,cmd):return '200'
    def nlst(self,parent):return [p for p in self.files if p.rsplit('/',1)[0]==parent]
    def mlsd(self,parent):return [(p.rsplit('/',1)[-1],{'type':'file'}) for p in self.nlst(parent)]
    def close(self):pass
    def retrbinary(self,cmd,take,**kwargs):
        import ftplib
        if cmd[5:] not in self.files:raise ftplib.error_perm('550')
        take(self.files[cmd[5:]])
    def rename(self,a,c):
        if self.fail and a.endswith('.cpu-bench-stage'):raise OSError('test rename failure')
        if c in self.files:raise OSError('overwrite rename forbidden')
        self.files[c]=self.files.pop(a)
def main():
    with tempfile.TemporaryDirectory() as tmp:
        pending=Path(tmp);plan=b.plan('pending',1,100,100);plan.update(architecture=32,cases=list(b.CASES),benchmark_sha256=b.sha(b'fixture'))
        (pending/'plan.json').write_text(json.dumps(plan));(pending/'cpusyncbench32.exe').write_bytes(b'fixture');step=pending/'step-00';step.mkdir();(step/'arm.json').write_text(json.dumps(dict(complete=True,step=0,flags=0)))
        ftp=FTP();remote='/data/wine-prefix/drive_c/orbis/cpu-sync-benchmark/pending-s00';ftp.files[remote+'.log']=b'partial log';ftp.files[remote+'.csv']=b'partial csv'
        original_connect=b.gpu.connect;b.gpu.connect=lambda _:ftp
        try:
            try:b.collect(SimpleNamespace(prepared=pending,step=0,max_logs=8))
            except ftplib.error_perm:pass
            else:raise AssertionError('Missing completion accepted')
            assert not list(step.glob('pending-s00.*'))
            ftp.files[remote+'.done']=b'status=fail\n';reject(lambda:b.collect(SimpleNamespace(prepared=pending,step=0,max_logs=8)))
            assert not list(step.glob('pending-s00.*'))
        finally:b.gpu.connect=original_connect
    assert b.result_directory({})=='cpu-sync-benchmark'
    assert b.result_directory({'result_directory':'cpu-sync-benchmark-r01'})=='cpu-sync-benchmark-r01'
    assert b.result_directory({'result_directory':'cpu-sync-benchmark-s09'})=='cpu-sync-benchmark-s09'
    assert b.result_directory({'result_directory':'cpu-sync-benchmark-s09-r01'})=='cpu-sync-benchmark-s09-r01'
    reject(lambda:b.result_directory({'result_directory':'../private'}))
    sample=b.plan('retry-test',1,100,100);stage=sample['stages'][8]
    request=b.next_config(sample,stage,'cpu-sync-benchmark-r01')
    assert request.endswith(b'--output-dir\nC:\\orbis\\cpu-sync-benchmark-r01\n')
    ftp=FTP();b.require_missing_results(ftp,sample,stage,{})
    for ext in ('log','csv','done'):
        remote=f'/data/wine-prefix/drive_c/orbis/cpu-sync-benchmark/retry-test-s08.{ext}'
        ftp.files[remote]=b'preserve';reject(lambda:b.require_missing_results(ftp,sample,stage,{}));assert ftp.files[remote]==b'preserve';del ftp.files[remote]
    assert [s['flags'] for s in b.plan('test',3,250,1000)['stages']]==list(b.SEQUENCE)*3
    for kwargs in [('BAD',1,100,100),('ok',0,100,100),('ok',1,99,100),('ok',1,100,5001)]:reject(lambda:b.plan(*kwargs))
    for mask in (0,1,3,7):assert b.cpu_config(mask).count(b'=1')==1+mask.bit_count()
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp);p,s,native=fixture(root);valid=b.validate_step(p,s,root);assert valid['pe_hits_observed']
        ftp=FTP();base='/data/wine-prefix/drive_c/orbis/cpu-sync-benchmark/unit-test-s07'
        for ext in ('log','csv','done'):ftp.files[base+'.'+ext]=(root/('unit-test-s07.'+ext)).read_bytes()
        receipt=json.loads((root/'arm.json').read_text())
        reject(lambda:b.require_corrupt_csv(ftp,p,s,receipt,root))
        csvpath=root/'unit-test-s07.csv';good_csv=csvpath.read_bytes();bad_csv=good_csv+b'\0';csvpath.write_bytes(bad_csv);ftp.files[base+'.csv']=bad_csv
        assert b.require_corrupt_csv(ftp,p,s,receipt,root)['csv_sha256']==b.sha(bad_csv)
        assert csvpath.read_bytes()==bad_csv  # Recovery classifier never repairs evidence.
        ftp.files[base+'.csv']=bad_csv+b'changed';reject(lambda:b.require_corrupt_csv(ftp,p,s,receipt,root));ftp.files[base+'.csv']=bad_csv
        nativepath=root/'run-0001.log';nativepath.write_text(native.replace('code_hash=abc','code_hash=wrong'));reject(lambda:b.require_corrupt_csv(ftp,p,s,receipt,root));nativepath.write_text(native)
        logpath=root/'unit-test-s07.log';good_log=logpath.read_bytes();logpath.write_bytes(good_log.replace(b'case=manual_wait status=pass',b'case=manual_wait status=fail'));ftp.files[base+'.log']=logpath.read_bytes();reject(lambda:b.require_corrupt_csv(ftp,p,s,receipt,root));logpath.write_bytes(good_log)
        csvpath.write_bytes(good_csv)
        assert valid['cases']['manual_wait']['mean_us_per_operation']==1.5
        arm=root/'arm.json';original_arm=arm.read_text();changed=json.loads(original_arm);changed['native_log_floor']=1;arm.write_text(json.dumps(changed));reject(lambda:b.validate_step(p,s,root));arm.write_text(original_arm)
        path=root/'run-0001.log'
        desktop=native.replace('C:\\orbis\\cpusyncbench32.exe','C:\\windows\\explorer.exe')
        assert b.native_benchmark_run(native,s) and not b.native_benchmark_run(desktop,s)
        path.write_text(desktop);reject(lambda:b.validate_step(p,s,root))
        for bad in [native.replace('flags=7','flags=3'),native.replace('effective_env=7','effective_env=3'),native.replace('07.04','07.03'),native+'crash signal=11\n']:
            path.write_text(bad);reject(lambda:b.validate_step(p,s,root))
        path.write_text(native.replace('hits=8','hits=0'));assert b.validate_step(p,s,root)['pe_hits_observed'] is False
        path.write_text(native);log=root/'unit-test-s07.log';original=log.read_text();log.write_text(original.replace('reference=0','reference=1'));reject(lambda:b.validate_step(p,s,root));log.write_text(original)
        csv=root/'unit-test-s07.csv';original=csv.read_text()
        for bad in [original.replace(',256,256',',256,nan',1),original+'unknown,0,0,256,1\n',original.replace('manual_wait,0,1','manual_wait,0,0')]:
            csv.write_text(bad);reject(lambda:b.validate_step(p,s,root))
    ftp=FTP();b.publish(ftp,'/x/config',b'new');assert ftp.files['/x/config']==b'new';assert b'old' in ftp.files.values()
    ftp=FTP(True)
    try:b.publish(ftp,'/x/config',b'new')
    except OSError:pass
    else:raise AssertionError('failure expected')
    assert ftp.files['/x/config']==b'old'
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp);p=b.plan('unit-test',1,100,100)
        p.update(app_version='07.04',compiled_code_hash='abc',architecture=32,cases=list(b.CASES),benchmark_sha256=b.sha(b'unit executable'))
        (root/'cpusyncbench32.exe').write_bytes(b'unit executable');(root/'plan.json').write_text(json.dumps(p))
        for s in p['stages']:
            folder=root/f'step-{s["step"]:02d}';folder.mkdir();fixture(folder)
            for f in list(folder.iterdir()):
                text=f.read_text().replace('step=7',f'step={s["step"]}').replace('flags=7',f'flags={s["flags"]}').replace('actual=7',f'actual={s["flags"]}').replace('effective_env=7',f'effective_env={s["flags"]}').replace('s07',f's{s["step"]:02d}')
                if f.name=='arm.json':text=json.dumps(dict(complete=True,step=s['step'],flags=s['flags'],gpu_flags=2))
                f.write_text(text)
                if 's07' in f.name:f.rename(folder/f.name.replace('s07',f's{s["step"]:02d}'))
        b.analyse(SimpleNamespace(prepared=root,out=root/'analysis.json'))
        result=json.loads((root/'analysis.json').read_text());assert len(result['summary'])==60 and len(result['comparisons'])==60
        assert all(r['eligible_for_interpretation'] for r in result['summary'])
        native=root/'step-07/run-0001.log';native.write_text(native.read_text().replace('hits=8','hits=0'))
        b.analyse(SimpleNamespace(prepared=root,out=root/'analysis.json'))
        result=json.loads((root/'analysis.json').read_text());assert not any(r['eligible_for_interpretation'] for r in result['summary'] if r['candidate_flags']==7)
    print('PASS: CPU A/B/A plans, evidence rejection, batch statistics, PE hit gating, FTP readback/rollback')
if __name__=='__main__':main()
