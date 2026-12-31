#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host check of tools/vk-h0/patch-mesa-ps4-vgpr-limit.py.

Compiles the patched line of Mesa's ac_fill_cu_info() with and without __PS4__:
252 on the PS4, 256 elsewhere. Also checks that the patch is idempotent, stops
on unknown source, and is part of the Mesa build.
"""
from pathlib import Path
import importlib.util
import os
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / 'tools/vk-h0/patch-mesa-ps4-vgpr-limit.py'

SOURCE = '''#include <stdio.h>
struct ac_cu_info { unsigned min_wave64_vgpr_alloc, max_vgpr_alloc, wave64_vgpr_alloc_granularity; };
static void fill(struct ac_cu_info *cu_info)
{
   cu_info->wave64_vgpr_alloc_granularity = 4;
   cu_info->min_wave64_vgpr_alloc = cu_info->wave64_vgpr_alloc_granularity;
   cu_info->max_vgpr_alloc = 256;
}
int main(void)
{
   struct ac_cu_info info;
   fill(&info);
   printf("%u %u\\n", info.max_vgpr_alloc, info.max_vgpr_alloc % info.wave64_vgpr_alloc_granularity);
   return 0;
}
'''


def main():
    spec = importlib.util.spec_from_file_location('vgpr_limit', SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    patched = module.patch(SOURCE)
    assert module.patch(patched) == patched, 'not idempotent'
    try:
        module.patch(SOURCE.replace('256', '512'))
    except SystemExit:
        pass
    else:
        raise AssertionError('unknown source was accepted')
    cc = shlex.split(os.environ.get('CC', 'cc'))
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / 'limit.c'
        source.write_text(patched)
        for flags, want in ((['-D__PS4__'], '252 0'), ([], '256 0')):
            binary = Path(tmp) / ('limit' + str(len(flags)))
            subprocess.run([*cc, *flags, '-Wall', '-Werror', '-o', str(binary), str(source)], check=True)
            got = subprocess.run([str(binary)], capture_output=True, text=True, check=True).stdout.strip()
            print(' '.join(flags) or 'other systems', '->', got)
            assert got == want, (flags, got, want)
    assert SCRIPT.name in (ROOT / 'tools/vk-h0/build-mesa.sh').read_text(), 'not run by build-mesa.sh'
    print('ok')


if __name__ == '__main__':
    main()
