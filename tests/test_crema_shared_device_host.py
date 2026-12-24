#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run actual transformed Crema wrappers and RADV lifetime functions with host GPU models.

Requires the pinned Mesa 26.0.8 archive, Crema source/port patch, a C compiler and ASan/UBSan.
Does not execute a GPU, emulate kernel memory reservations or establish PS4 acceptance.
"""
import argparse
import importlib.util
from pathlib import Path
import os
import re
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
RADV = 'src/amd/vulkan/winsys/amdgpu/radv_amdgpu_winsys.c'


def function(text, name):
    at = re.search(r'^' + re.escape(name) + r'\(', text, re.M).start()
    begin = text.rfind('\n', 0, at - 1) + 1
    opening = text.index('{', at)
    depth, end = 1, opening + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[begin:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--crema', type=Path, required=True)
    parser.add_argument('--compiler', default=os.environ.get('CC', 'cc'))
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('instance_patch', ROOT / 'tools/vk-h0/patch-mesa-instance-winsys.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        target = work / RADV
        target.parent.mkdir(parents=True)
        with tarfile.open(args.archive) as archive:
            target.write_bytes(archive.extractfile('mesa-26.0.8/' + RADV).read())
        port = args.crema.parents[2] / 'patches/mesa-ps4.patch'
        sections = re.split(r'(?=^diff --git )', port.read_text(), flags=re.M)
        selected = [s for s in sections if s.startswith('diff --git a/' + RADV + ' ')]
        assert len(selected) == 1, 'Expected one RADV winsys port section'
        subprocess.run(['patch', '--batch', '-p1'], cwd=work, input=selected[0], text=True, check=True)
        original = target.read_text()
        transformed = module.patch(original)
        assert module.patch(transformed) == transformed
        try:
            module.patch(original.replace('static struct hash_table *winsyses = NULL;', '/* changed context */'))
        except ValueError:
            pass
        else:
            raise AssertionError('Changed context accepted')
        target.write_text(transformed)
        common = work / 'src/amd/common/ac_ps4_drm.c'
        common.parent.mkdir(parents=True)
        common.write_text(args.crema.read_text())
        for name in ('telemetry', 'traces', 'release', 'shared-device'):
            subprocess.run(['python3', str(ROOT / f'tools/vk-h0/patch-crema-{name}.py'), str(common)],
                           check=True, capture_output=True)
        shared = common.read_text()
        start = shared.index('/* OrbisDesk 06.64: one shared device */')
        wrappers = shared[start:shared.index('\nint\nac_drm_device_get_fd', start)]
        subprocess.run(['python3', str(ROOT / 'tools/vk-h0/patch-crema-shared-device.py'), str(common)], check=True)
        assert common.read_text() == shared
        declarations = 'static simple_mtx_t winsys_creation_mutex = SIMPLE_MTX_INITIALIZER;\n'
        declarations += 'static struct hash_table *winsyses = NULL;\n'
        names = ('ps4_winsys_key', 'radv_amdgpu_winsys_query_info', 'radv_amdgpu_winsys_destroy',
                 'radv_amdgpu_winsys_filter_perftest_flags', 'radv_amdgpu_winsys_create')
        functions = declarations + '\n'.join(function(transformed, name) for name in names)
        fixture = (ROOT / 'tests/crema_shared_device_host.c').read_text()
        source = fixture.replace('/* INSERT SHARED WRAPPERS */', wrappers).replace('/* INSERT RADV FUNCTIONS */', functions)
        path = work / 'shared_device.c'
        path.write_text(source)
        for ps4 in (True, False):
            binary = work / ('ps4' if ps4 else 'amdgpu')
            command = [args.compiler, '-std=c11', '-D_GNU_SOURCE', '-g', '-O1', '-Wall', '-Wextra',
                       '-Werror=implicit-function-declaration', '-Werror=incompatible-pointer-types',
                       '-Wno-unused-parameter', '-Wno-unused-function', '-fsanitize=address,undefined',
                       '-fno-omit-frame-pointer', '-fno-pie', '-no-pie', '-pthread']
            if ps4:
                command.append('-D__PS4__')
            subprocess.run([*command, str(path), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=60)
    print('PASS: pinned patch contexts/idempotence and actual PS4/non-PS4 RADV create/query/destroy paths')


if __name__ == '__main__':
    main()
