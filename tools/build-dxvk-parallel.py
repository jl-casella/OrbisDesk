#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build and stage pinned x86 D3D9 with configurable CS wake coordination."""
import argparse,hashlib,json,os,shutil,subprocess
from pathlib import Path
from dxvk_parallel import patch,once
from dxvk_cs_experiments import patch as patch_cs
ROOT=Path(__file__).resolve().parents[1]
PIN='c3dd74be6baec53786d4e064a572185b70347a17'
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--source',type=Path,default=ROOT/'.deps/dxvk/source');p.add_argument('--work',type=Path,default=ROOT/'build/dxvk-parallel');p.add_argument('--out',type=Path,default=ROOT/'out/dxvk-parallel');p.add_argument('--jobs',type=int,default=8);a=p.parse_args()
    if subprocess.check_output(['git','-C',str(a.source),'rev-parse','HEAD'],text=True).strip()!=PIN:raise SystemExit('Wrong DXVK source pin')
    if subprocess.check_output(['git','-C',str(a.source),'status','--porcelain','--untracked-files=no'],text=True).strip():raise SystemExit('Pinned DXVK source has tracked edits')
    submodules=subprocess.check_output(['git','-C',str(a.source),'submodule','status','--recursive'],text=True)
    if any(line[:1] in ('-','+','U') for line in submodules.splitlines()):raise SystemExit('DXVK submodules do not match pinned gitlinks')
    a.work.mkdir(parents=True,exist_ok=True);src=a.work/'source'
    if src.exists():raise SystemExit('Use a fresh private DXVK work directory')
    shutil.copytree(a.source,src,ignore=shutil.ignore_patterns('.git'))
    patch(src)
    patch_cs(src)
    for name in ("pw_cs_format_cache.h","pw_cs_dxvk_trace.h"):
        shutil.copy2(ROOT/"platform/ps4"/name,src/"src/dxvk"/name)
    # Compile the loader order in source, rather than relying on DLL string layout.
    loader=src/'src/vulkan/vulkan_loader.cpp';s=loader.read_text();s=once(s,'"winevulkan.dll",\n      "vulkan-1.dll"','"vulkan-1.dll",\n      "winevulkan.dll"');loader.write_text(s)
    cross=src/'parallel-win32.txt';s=(src/'build-win32.txt').read_text();s=once(s,"cpp = 'i686-w64-mingw32-g++'","cpp = 'i686-w64-mingw32-g++-posix'");cross.write_text(s)
    home=Path.home()/'vk-h0';meson=home/'mesa-venv/bin/meson';env=dict(os.environ);env['PATH']=str(home/'host-tools/bin')+':'+env.get('PATH','');env['CXXFLAGS']=env.get('CXXFLAGS','')+' -I'+str(src/'include/native/directx')
    build=a.work/'build.w32';prefix=a.work/'install';log=a.work/'build.log'
    with log.open('w') as f:
        for cmd in [[str(meson),'setup',str(build),str(src),'--cross-file',str(cross),'--buildtype=release','--prefix',str(prefix),'--wrap-mode=nodownload','-Denable_dxgi=false','-Denable_d3d9=true','-Denable_d3d8=false','-Denable_d3d10=false','-Denable_d3d11=false'],[str(meson),'compile','-C',str(build),'-j',str(a.jobs)],[str(meson),'install','-C',str(build)]]:subprocess.run(cmd,env=env,stdout=f,stderr=subprocess.STDOUT,check=True)
    dll=prefix/'bin/d3d9.dll';imports=subprocess.check_output(['i686-w64-mingw32-objdump','-p',str(dll)],text=True)
    if 'winpthread' in imports.lower():raise SystemExit('Unexpected winpthread dependency')
    sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest();sources=['tools/build-dxvk-parallel.py','tools/dxvk_parallel.py','tools/dxvk_cs_experiments.py','platform/ps4/pw_cs_format_cache.h','platform/ps4/pw_cs_dxvk_trace.h']
    manifest={'schema':1,'source_commit':PIN,'dll':str(dll),'sha256':sha(dll),'loader_patched_in_source':True,'sources':{n:sha(ROOT/n) for n in sources},'adapted':{n:sha(src/n) for n in ['src/dxvk/dxvk_cs.cpp','src/dxvk/dxvk_cs.h','src/vulkan/vulkan_loader.cpp','src/dxvk/dxvk_adapter.cpp','src/dxvk/dxvk_context.cpp','src/dxvk/dxvk_adapter.h','src/d3d9/d3d9_device.cpp','src/util/util_flush.cpp']},'physical_validation':'pending'}
    (a.work/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n');print(json.dumps(manifest,indent=2))
    a.out.mkdir(parents=True,exist_ok=True)
    shutil.copy2(dll,a.out/'d3d9.dll')
    (a.out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
if __name__=='__main__':main()
