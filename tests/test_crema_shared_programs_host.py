#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The programs of Crema's shared device are kept apart (tools/vk-h0/patch-crema-shared-programs.py).

Runs the transformed Crema functions (contexts, deferred frees, fence waits) under ASan/UBSan, with the kernel's
memory calls and the GPU modeled. Requires the pinned Mesa 26.0.8 archive, the Crema source and a C compiler.
Does not execute a GPU or establish PS4 acceptance.
"""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / 'tools/vk-h0'
WINSYS = 'src/amd/vulkan/winsys/amdgpu/'
RADV = [WINSYS + name for name in ('radv_amdgpu_winsys.c', 'radv_amdgpu_bo.c', 'radv_amdgpu_cs.c')]
CREMA = 'src/amd/common/ac_ps4_drm.c'
FUNCTIONS = ('ac_ps4_bo_set_owner', 'ac_ps4_va_set_owner', 'ac_ps4_ctx_set_owner', 'ps4_pw_owner_idle',
             'ps4_run_deferred_ex', 'ps4_run_deferred', 'ps4_defer', 'ac_drm_cs_ctx_create2', 'ac_drm_cs_ctx_free',
             'ps4_syncobj', 'ps4_add_point', 'ps4_point_submitted', 'ps4_payload', 'ps4_binary_signalled',
             'ps4_create', 'ps4_pending_seq', 'ps4_wait_common')


def function(text, name):
    for match in re.finditer(r'^' + name + r'\(', text, re.M):
        opening = text.index('{', match.start())
        if ';' in text[match.start():opening]:
            continue  # a declaration
        depth, end = 1, opening + 1
        while depth:
            depth += (text[end] == '{') - (text[end] == '}')
            end += 1
        return text[text.rfind('\n', 0, match.start() - 1) + 1:end]
    raise AssertionError('No function ' + name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--crema', type=Path, required=True)
    parser.add_argument('--compiler', default=os.environ.get('CC', 'cc'))
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('programs', TOOLS / 'patch-crema-shared-programs.py')
    programs = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(programs)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        with tarfile.open(args.archive) as archive:
            for name in RADV:
                (work / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).write_bytes(archive.extractfile('mesa-26.0.8/' + name).read())
        port = (args.crema.parents[2] / 'patches/mesa-ps4.patch').read_text()
        sections = [s for s in re.split(r'(?=^diff --git )', port, flags=re.M)
                    if any(s.startswith('diff --git a/' + name + ' ') for name in RADV)]
        assert len(sections) == len(RADV), 'Expected one port section for each winsys file'
        subprocess.run(['patch', '--batch', '-p1'], cwd=work, input=''.join(sections), text=True, check=True,
                       stdout=subprocess.DEVNULL)
        crema = work / CREMA
        crema.parent.mkdir(parents=True)
        crema.write_text(args.crema.read_text())
        for name in ('telemetry', 'traces', 'release', 'shared-device'):
            subprocess.run(['python3', str(TOOLS / f'patch-crema-{name}.py'), str(crema)], check=True,
                           stdout=subprocess.DEVNULL)
        subprocess.run(['python3', str(TOOLS / 'patch-mesa-instance-winsys.py'), str(work)], check=True)
        before = crema.read_text()
        try:
            programs.patch_crema(before.replace('d.seq = dev->last_seq;', 'd.seq = 0;'))
        except ValueError:
            pass
        else:
            raise AssertionError('Changed context accepted')
        command = ['python3', str(TOOLS / 'patch-crema-shared-programs.py'), str(work)]
        subprocess.run(command, check=True)
        patched = {name: (work / name).read_text() for name in RADV + [CREMA]}
        subprocess.run(command, check=True)
        assert patched == {name: (work / name).read_text() for name in patched}, 'Not idempotent'
        # every address range, buffer and queue context RADV makes on the PS4 gets its owner
        buffers, contexts = patched[RADV[1]], patched[RADV[2]]
        assert buffers.count('ac_ps4_va_set_owner(va_handle, ws);') == 2
        assert buffers.count('ac_ps4_bo_set_owner(buf_handle, ws);') == 1
        assert contexts.count('ac_ps4_ctx_set_owner(ws->dev, ctx->ctx_handle, ws);') == 1
        # patch-mesa-perf-experiments.py runs later in build-mesa.sh and edits the same wait and submission code
        spec = importlib.util.spec_from_file_location('perf', TOOLS / 'patch-mesa-perf-experiments.py')
        perf = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(perf)
        combined = perf.patch_winsys(patched[CREMA])
        assert 'next->ctx_id != job->ctx_id' in combined and 'job.ctx_id = ctx_id;' in combined
        # the transformed device functions, whole
        text = patched[CREMA]
        fixture = (ROOT / 'tests/crema_shared_programs_host.c').read_text()
        source = fixture.replace('/* INSERT CREMA FUNCTIONS */', '\n\n'.join(function(text, n) for n in FUNCTIONS))
        (work / 'programs.c').write_text(source)
        subprocess.run([args.compiler, '-std=c11', '-D_GNU_SOURCE', '-g', '-O1', '-Wall', '-Wextra',
                        '-Werror=implicit-function-declaration', '-Wno-unused-parameter', '-Wno-sign-compare',
                        '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-pthread',
                        str(work / 'programs.c'), '-o', str(work / 'programs')], check=True)
        subprocess.run([str(work / 'programs')], check=True, timeout=120)
    print('PASS: pinned contexts, idempotence and owners of buffers, address ranges and contexts')


if __name__ == '__main__':
    main()
