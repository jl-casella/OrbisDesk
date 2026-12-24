#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the own PE64 Vulkan benchmark against an existing Windows Vulkan loader."""
import argparse,hashlib,json,shutil,subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SOURCES=('fixtures/win32/perfbench64.c','fixtures/win32/perfbench_stats.h','tools/build-perfbench.py')
def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc',default='x86_64-w64-mingw32-gcc')
    parser.add_argument('--headers',type=Path,default=Path.home()/'vk-h0/vk-headers/include')
    parser.add_argument('--loader',type=Path,default=Path.home()/'vk-h0/build/vk-loader/loader')
    args=parser.parse_args();work=ROOT/'build/perfbench';work.mkdir(parents=True,exist_ok=True)
    out=ROOT/'out/perfbench64.exe';out.parent.mkdir(parents=True,exist_ok=True)
    compiler=shutil.which(args.cc)
    if not compiler:raise SystemExit('Missing benchmark compiler: '+args.cc)
    command=[compiler,'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-Wno-missing-field-initializers','-Wno-cast-function-type','-mwindows','-Wl,--no-insert-timestamp',
             '-I'+str(args.headers),str(ROOT/SOURCES[0]),'-L'+str(args.loader),'-lvulkan-1','-luser32','-lgdi32','-o',str(out)]
    with (work/'build.log').open('w') as log:subprocess.run(command,check=True,stdout=log,stderr=subprocess.STDOUT)
    sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
    manifest={'schema':1,'workload_schema':2,'executable':'out/perfbench64.exe','sha256':sha(out),'bytes':out.stat().st_size,
              'source_hashes':{n:sha(ROOT/n) for n in SOURCES},'command':command,
              'compiler_version':subprocess.check_output([compiler,'--version'],text=True).splitlines()[0],
              'physical_validation':'pending'}
    (work/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n');print(json.dumps(manifest,indent=2))
if __name__=='__main__':main()
