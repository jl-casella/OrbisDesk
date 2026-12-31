#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""raster_8rb=1: all 8 render backends when RADV drives 2 shader engines (a base PS4, or a Pro with PS4 PRO MODE off).

Mesa's PA_SC_RASTER_CONFIG for Bonaire, 0x16000012, is for 2 engines of 2 backends: one packer each. The PS4's GPU has 4
backends per engine, so half of them get no pixels. 0x2a00161a uses both packers; on a PS4 Pro limited to engines 0-1 it
drew correctly (docs/PS4_PRO_NEO.md). Not run on a base PS4. The 4-engine Neo configuration never changes.
Off by default (platform/ps4/pw_perf_experiments.h). Runs after patch-crema-neo.py and patch-mesa-perf-experiments.py.
Idempotent; usage: patch-mesa-raster-8rb.py MESA_SRC
"""
import pathlib, sys

MARK = 'OrbisDesk raster 8rb v1'
OLD = '''   unsigned se_width = 8 << G_028350_SE_XSEL_GFX6(raster_config);
'''
NEW = '''#ifdef __PS4__
   /* ''' + MARK + ''' */
   if (info->family == CHIP_BONAIRE && info->max_se == 2 && pw_exp_enabled(PW_EXP_RASTER_8RB)) {
      raster_config = 0x2a00161a;
      raster_config_1 = 0x00000000;
   }
#endif

'''


def patch(text):
    if MARK in text:
        return text
    if '#354 neo' not in text or text.count(OLD) != 1:
        raise SystemExit('Unexpected context in ac_gpu_info.c (raster 8rb)')
    return '#ifdef __PS4__\n#include "pw_perf_experiments.h"\n#endif\n' + text.replace(OLD, NEW + OLD)


if __name__ == '__main__':
    path = pathlib.Path(sys.argv[1]) / 'src/amd/common/ac_gpu_info.c'
    path.write_text(patch(path.read_text()))
    print('patch-mesa-raster-8rb: applied')
