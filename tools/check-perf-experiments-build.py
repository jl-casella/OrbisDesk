#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile changed native/Mesa units privately using the existing pinned build recipes.

Read-only use of another workspace and the graphics build. Does not link a package or
write into shared Mesa sources/sysroots/output directories.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shlex
import subprocess

ROOT=Path(__file__).resolve().parents[1]


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--workspace',type=Path,required=True)
    parser.add_argument('--mesa-source',type=Path,required=True)
    parser.add_argument('--mesa-build',type=Path,required=True)
    args=parser.parse_args()
    work=ROOT/'build/perf-experiments-check';work.mkdir(parents=True,exist_ok=True)
    spec=importlib.util.spec_from_file_location('perf_patch',ROOT/'tools/vk-h0/patch-mesa-perf-experiments.py')
    patch=importlib.util.module_from_spec(spec);spec.loader.exec_module(patch)
    records=[]
    compile_db=json.loads(subprocess.check_output(['ninja','-C',str(args.mesa_build),'-t','compdb'],text=True))
    transforms={'src/amd/common/ac_ps4_drm.c':patch.patch_winsys,
                'src/amd/vulkan/meta/radv_meta_buffer.c':patch.patch_buffer,
                'src/amd/vulkan/radv_cmd_buffer.c':patch.patch_commands}
    for relative,transform in transforms.items():
        original=args.mesa_source/relative
        data=original.read_text();modified=transform(data)
        target=work/'source'/relative;target.parent.mkdir(parents=True,exist_ok=True);target.write_text(modified)
        matches=[c for c in compile_db if Path(c['file']).name==original.name and c['file'].endswith(relative)]
        if len(matches)!=1:raise SystemExit('Expected one compile recipe for '+relative)
        entry=matches[0];command=shlex.split(entry['command']);obj=work/(original.stem+'.o')
        command=[str(target) if a==entry['file'] else str(obj) if a==entry['output'] else
                 str(obj)+'.d' if a==entry['output']+'.d' else a for a in command]
        command+=['-I'+str(ROOT/'platform/ps4'),'-I'+str(original.parent)]
        result=subprocess.run(command,cwd=entry['directory'],capture_output=True,text=True)
        (work/(original.stem+'.log')).write_text(result.stdout+result.stderr)
        if result.returncode:raise SystemExit(relative+' failed:\n'+result.stderr[-6000:])
        records.append({'source':relative,'original_sha256':hashlib.sha256(data.encode()).hexdigest(),
                        'transformed_sha256':hashlib.sha256(modified.encode()).hexdigest(),'command':command,'status':'compiled'})
    base=json.loads((args.workspace/'build/wine-boot/link-report.json').read_text())
    flags=[a.replace(str(args.workspace/'platform/ps4'),str(ROOT/'platform/ps4')) for a in base['helper_compile_flags']]
    for relative in ('native/wine_vk_runtime.c','native/wine_hardware.c','native/pop_wine_child.c','platform/ps4/pw_wine_sink_ps4.c'):
        path=ROOT/relative;obj=work/(path.stem+'.o')
        command=[*flags,'-DPW_SINK_GPU','-I'+str(ROOT/'native'),'-c',str(path),'-o',str(obj)]
        result=subprocess.run(command,cwd=args.workspace,capture_output=True,text=True)
        (work/(path.stem+'.log')).write_text(result.stdout+result.stderr)
        if result.returncode:raise SystemExit(relative+' failed:\n'+result.stderr[-6000:])
        records.append({'source':relative,'sha256':hashlib.sha256(path.read_bytes()).hexdigest(),'command':command,'status':'compiled'})
    # The earlier boot/diagnostic link has no RADV runtime. Its sink must retain no new imports.
    command=[*flags,'-I'+str(ROOT/'native'),'-c',str(ROOT/'platform/ps4/pw_wine_sink_ps4.c'),'-o',str(work/'sink-basic.o')]
    subprocess.run(command,cwd=args.workspace,check=True,capture_output=True,text=True)
    symbols=subprocess.check_output(['llvm-nm-19','--undefined-only',str(work/'sink-basic.o')],text=True)
    if 'pw_exp_' in symbols:raise SystemExit('Basic boot sink unexpectedly imports performance runtime')
    inputs=('native/hw_perf_experiments.h','platform/ps4/pw_perf_experiments.h',
            'platform/ps4/pw_perf_experiments.inc.c','tools/vk-h0/patch-mesa-perf-experiments.py')
    report={'schema':1,'kind':'compile-only','hardware_validation':'not_run','package_linked':False,
            'experiment_inputs':{n:hashlib.sha256((ROOT/n).read_bytes()).hexdigest() for n in inputs},'records':records}
    (work/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    print('PASS: three real Mesa units and four native units compiled; basic sink has no experiment imports; no package/hardware acceptance')


if __name__=='__main__':main()
