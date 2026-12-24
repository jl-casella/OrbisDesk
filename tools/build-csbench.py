#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the one PE32 synchronization + D3D9 campaign executable."""
import hashlib,json,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def main():
    out=ROOT/'out/csbench';out.mkdir(parents=True,exist_ok=True)
    sources=['fixtures/win32/csbench32.c','fixtures/win32/syncbench_cpu.h','tools/build-csbench.py']
    exe=out/'csbench32.exe';cc='i686-w64-mingw32-gcc'
    cmd=[cc,'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-format-truncation','-Wl,--no-insert-timestamp',str(ROOT/sources[0]),'-ld3d9','-luser32','-o',str(exe)]
    with (out/'build.log').open('w') as log:subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT,check=True)
    sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
    manifest={'schema':1,'sha256':sha(exe),'bytes':exe.stat().st_size,'command':cmd,'compiler':subprocess.check_output([cc,'--version'],text=True).splitlines()[0],'source_hashes':{n:sha(ROOT/n) for n in sources},'cpu_cases':20,'graphics_cases':5,'stages_per_repeat':48,'baseline_cpu_flags':3,'valid_cpu_flags':[3,7],'physical_validation':'pending'}
    (out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n');print(json.dumps(manifest,indent=2))
if __name__=='__main__':main()
