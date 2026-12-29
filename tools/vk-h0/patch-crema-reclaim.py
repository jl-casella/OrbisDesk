#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""OrbisDesk: a GPU buffer that nothing can hold gets the direct memory Wine's decommits kept, then one more try.

Wine keeps the direct memory of pages a game decommitted (tools/build-audio-ps4.py, pw_decommit_host) and gives it back
when one of its own commits fails, or before the desktop starts a program (pw_direct_reclaim_all). RADV's buffers come
from the same pool, but their failure gave nothing back: a game could be refused a buffer while its own decommitted
pages still held memory.

This runs only where the allocation was about to fail: after the quarantine release, the single range and the pieces
(patch-crema-pieces.py, which borrow from the mini-app pool too when that is on). Wine's pw_direct_reclaim_gpu gives the
kept memory back and the buffer is tried once more, as one range and then in pieces. A buffer that fits as before never
gets here. When nothing was kept, or Wine's memory lock stays busy, the buffer fails (or borrows its last-resort dmem0
range) as before. The reference is weak: a program without Wine's ntdll (the probes) has no such function.
"radv/ps4: reclaim: ..." gives the first 32 of these tries and their result.

Run by tools/vk-h0/build-mesa.sh (VARIANT=wine) after patch-crema-minipool.py, on the Mesa tree's ac_ps4_drm.c.
"""
import argparse, pathlib
parser = argparse.ArgumentParser(); parser.add_argument('source', type=pathlib.Path)
path = parser.parse_args().source
text = path.read_text()
marker = '/* OrbisDesk: reclaim for the GPU */'
if marker in text:
    raise SystemExit(0)
if '/* OrbisDesk: mini-app pool (see' not in text:
    raise SystemExit('patch-crema-reclaim: run patch-crema-minipool.py first')

edits = [
    ('''int
ac_drm_bo_alloc(ac_drm_device *dev, struct amdgpu_bo_alloc_request *req, ac_drm_bo *out)
{''', '''/* OrbisDesk: reclaim for the GPU */
/* Wine's virtual.c (tools/build-audio-ps4.py): gives back the direct memory decommits kept; the bytes given back */
extern size_t pw_direct_reclaim_gpu(void) __attribute__((weak));

/* the last try before a buffer fails (see tools/vk-h0/patch-crema-reclaim.py); r: the failure so far */
static int
ps4_pw_reclaim_retry(struct amdgpu_bo *bo, uint64_t align, int type, int r)
{
   const uint64_t total = bo->size + PS4_TAIL;
   const size_t freed = pw_direct_reclaim_gpu ? pw_direct_reclaim_gpu() : 0;
   if (!freed)
      return r;
   int now = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, align, type, &bo->phys);
   if (now && total >= PS4_PW_PIECES_FROM)
      now = ps4_pw_alloc_pieces(bo, total, align, type);
   static unsigned logged;
   if (logged++ < 32)
      ps4_log("radv/ps4: reclaim: Wine gave back %llu bytes; bo of %llu bytes %s (%u pieces)\\n",
              (unsigned long long)freed, (unsigned long long)bo->size, now ? "still does not fit" : "fits now",
              bo->pw_npieces);
   return now ? r : 0;
}

int
ac_drm_bo_alloc(ac_drm_device *dev, struct amdgpu_bo_alloc_request *req, ac_drm_bo *out)
{'''),
    # before the mini-app pool's last resort and the failure
    ('''   if (r && ps4_mp_enabled()) {
      off_t phys;
      const int mr = ''', '''   if (r)
      r = ps4_pw_reclaim_retry(bo, align, type, r);
   if (r && ps4_mp_enabled()) {
      off_t phys;
      const int mr = '''),
]
for old, new in edits:
    if text.count(old) != 1:
        raise SystemExit('patch-crema-reclaim: unexpected context (%d matches): %s' % (text.count(old), old[:70]))
    text = text.replace(old, new, 1)
path.write_text(text)
print('crema reclaim', path)
