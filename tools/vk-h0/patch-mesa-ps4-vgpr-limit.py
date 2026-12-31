#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""ACO: a shader gets at most 252 of the 256 vector registers on the PS4.

A compute wave that allocates all 256 VGPRs of a SIMD never finishes on a base
PS4 (firmware 9.00): the queue stops and the game's picture freezes. Playrooms
(Steam 5037510) froze this way in its ending, on HDRP's deferred lighting
variant 12. It needs 146 VGPRs, but only one wave fits per SIMD above 128, so
ACO's register allocator uses everything up to the limit (COMPUTE_PGM_RSRC1
asked for 256).

Measured with small compute shaders, 1024 waves each: 20, 124, 164, 188, 204,
220, 228, 236, 244, 248 and 252 VGPRs finished with the right results, 256 did
not finish within 12 s. Why is not known; the system keeping some registers
for itself would explain it. Not measured: pixel and vertex shaders, PS4 Pro.

VGPRs are allocated in steps of 4, so 252 is the next lower limit. The number
of waves per SIMD is unchanged. A shader that needs more than 252 spills.
The build id is a hash of the patched sources, so no shader compiled with the
old limit is loaded from the disk cache.
Idempotent; usage: patch-mesa-ps4-vgpr-limit.py MESA_SRC
"""
import pathlib
import sys

MARK = 'OrbisDesk PS4 VGPR limit v1'
OLD = '''   cu_info->max_vgpr_alloc = 256;
'''
NEW = OLD + '''#ifdef __PS4__
   /* ''' + MARK + ''': a wave that allocates all 256 never finishes. */
   cu_info->max_vgpr_alloc = 252;
#endif
'''


def patch(text):
    if MARK in text:
        return text
    if text.count(OLD) != 1:
        raise SystemExit('Unexpected context in ac_gpu_info.c (PS4 VGPR limit)')
    return text.replace(OLD, NEW)


if __name__ == '__main__':
    path = pathlib.Path(sys.argv[1]) / 'src/amd/common/ac_gpu_info.c'
    path.write_text(patch(path.read_text()))
    print('patch-mesa-ps4-vgpr-limit: applied')
