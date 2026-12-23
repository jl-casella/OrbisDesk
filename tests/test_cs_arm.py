#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Simulated FTP verifies the new driver's gates, before any request is armed."""
import importlib.util,json,tempfile,ftplib
from pathlib import Path
from types import SimpleNamespace
ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('cs_arm',ROOT/'tools/cs-benchmark.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
class FTP:
    def __init__(self):
        self.files={'/data/orbisdesk/w303/run-0001.log':b'W303 app_version=00.00 code_hash=test '};self.dirs={'/data','/data/orbisdesk','/data/orbisdesk/w303','/data/wine-prefix/drive_c/orbis'}
    def mlsd(self,path):
        prefix=path.rstrip('/')+'/'
        if path not in self.dirs:raise ftplib.error_perm('550 absent')
        for name in self.dirs|set(self.files):
            if name.startswith(prefix) and '/' not in name[len(prefix):]:yield name[len(prefix):],{'type':'dir' if name in self.dirs else 'file'}
    def mkd(self,path):
        if path in self.dirs:raise ftplib.error_perm('550 exists')
        self.dirs.add(path)
    def cwd(self,path):pass
    def close(self):pass
def reject(fn):
    try:fn()
    except ValueError:return
    raise AssertionError('Invalid arming accepted')
with tempfile.TemporaryDirectory() as directory:
    root=Path(directory);runtime={};ftp=FTP()
    for path in ('wine-prefix/drive_c/orbis/csbench32.exe','wine-prefix/drive_c/windows/syswow64/d3d9.dll','wine-prefix/drive_c/windows/syswow64/winevulkan.dll','wine/lib/wine/x86_64-windows/wow64.dll'):
        name=path;ftp.files['/data/'+name]=path.encode();runtime[name]=dict(sha256=m.sha(path.encode()))
    manifest=dict(cs_experiments=dict(benchmark=dict(stages_per_repeat=48),pe_with_object_lanes=True),app_version='00.00',performance_experiments=dict(compiled_code_hash='test'),runtime_files=runtime)
    (root/'manifest.json').write_text(json.dumps(manifest));prepared=root/'prepared'
    m.prepare(SimpleNamespace(manifest=root/'manifest.json',out=prepared,session='armtest',repeats=1))
    m.gpu.connect=lambda a:ftp;m.gpu.retrieve=lambda f,path,*limit:f.files[path]
    m.cpu.publish=lambda f,path,data:f.files.__setitem__(path,data) # transaction itself is covered by CPU driver tests
    args=SimpleNamespace(prepared=prepared,host='simulated',port=2121,title_closed=False)
    reject(lambda:m.arm(args));args.title_closed=True
    path=next(k for k in ftp.files if k.endswith('d3d9.dll'));original=ftp.files[path];ftp.files[path]=b'stale'
    reject(lambda:m.arm(args));assert m.STATE+'/request.txt' not in ftp.files;ftp.files[path]=original
    legacy='/data/orbisdesk/parallel-benchmark';ftp.dirs.add(legacy);ftp.files[legacy+'/active.txt']=b'busy'
    reject(lambda:m.arm(args));assert m.STATE+'/request.txt' not in ftp.files;del ftp.files[legacy+'/active.txt']
    m.arm(args);assert ftp.files[m.STATE+'/request.txt']==b'session=armtest\nrepeats=1\n';reject(lambda:m.arm(args))
print('PASS: manifest preparation, all four runtime identities, title closure, competing campaigns, missing legacy directories and duplicate arming gates')
