#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build standalone CPU suites without changing any prepared package/runtime."""
import argparse,hashlib,json,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SOURCES=('fixtures/win32/syncbench.c','fixtures/win32/syncbench_cpu.h','tools/build-cpu-syncbench.py')
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out',type=Path,default=ROOT/'out/cpu-syncbench');a=p.parse_args()
    a.out.mkdir(parents=True,exist_ok=True);manifest={'schema':1,'workload_schema':1,'source_hashes':{},'executables':{},'physical_validation':'pending'}
    sha=lambda f:hashlib.sha256(f.read_bytes()).hexdigest()
    manifest['source_hashes']={n:sha(ROOT/n) for n in SOURCES}
    for arch,cc in ((32,'i686-w64-mingw32-gcc'),(64,'x86_64-w64-mingw32-gcc')):
        compiler=shutil.which(cc)
        if not compiler:raise SystemExit('Missing compiler: '+cc)
        target=a.out/f'cpusyncbench{arch}.exe'
        cmd=[compiler,'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-misleading-indentation','-Wno-format-truncation','-Wl,--no-insert-timestamp',str(ROOT/SOURCES[0]),'-luser32','-o',str(target)]
        with (a.out/f'build-{arch}.log').open('w') as log:subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT,check=True)
        manifest['executables'][str(arch)]={'name':target.name,'sha256':sha(target),'bytes':target.stat().st_size,'command':cmd,'compiler':subprocess.check_output([compiler,'--version'],text=True).splitlines()[0]}
    (a.out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n');print(json.dumps(manifest,indent=2))
if __name__=='__main__':main()
