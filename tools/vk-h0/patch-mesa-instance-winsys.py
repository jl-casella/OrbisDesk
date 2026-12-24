#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keep PS4 RADV winsys configuration per instance over the shared Crema device.

The device cookie is now identical for every instance. Reusing its RADV winsys would
reuse cached GPU info too, hiding later PS4 PRO MODE changes while an older instance
is alive. Preserve the previous per-instance RADV lifetime, without reserving another
Crema device or GPU VA window. Non-PS4 builds retain Mesa's device-cookie lookup.
"""
import argparse
from pathlib import Path

MARK = '/* OrbisDesk: per-instance RADV winsys on PS4 */'


def patch(text):
    if MARK in text:
        return text
    edits = [
        ('static struct hash_table *winsyses = NULL;\n',
         'static struct hash_table *winsyses = NULL;\n\n' + MARK + '''
static void *
ps4_winsys_key(struct radv_amdgpu_winsys *ws)
{
#ifdef __PS4__
   /* Distinct RADV snapshots can share Crema's device, heaps and submission queue. */
   return ws;
#else
   return (void *)ac_drm_device_get_cookie(ws->dev);
#endif
}
'''),
        ('_mesa_hash_table_remove_key(winsyses, (void *)ac_drm_device_get_cookie(ws->dev));',
         '_mesa_hash_table_remove_key(winsyses, ps4_winsys_key(ws));'),
        ('   struct hash_entry *entry = _mesa_hash_table_search(winsyses, (void *)ac_drm_device_get_cookie(dev));',
         '''   struct hash_entry *entry = NULL;
#ifndef __PS4__
   entry = _mesa_hash_table_search(winsyses, (void *)ac_drm_device_get_cookie(dev));
#endif'''),
        ('_mesa_hash_table_insert(winsyses, (void *)ac_drm_device_get_cookie(dev), ws);',
         '_mesa_hash_table_insert(winsyses, ps4_winsys_key(ws), ws);'),
    ]
    for old, new in edits:
        if text.count(old) != 1:
            raise ValueError('RADV winsys context changed: ' + old)
        text = text.replace(old, new, 1)
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    args = parser.parse_args()
    path = args.source / 'src/amd/vulkan/winsys/amdgpu/radv_amdgpu_winsys.c'
    path.write_text(patch(path.read_text()))


if __name__ == '__main__':
    main()
