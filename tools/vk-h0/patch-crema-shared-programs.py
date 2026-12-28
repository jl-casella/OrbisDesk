#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keep the programs of Crema's one shared device apart (review of PR 338).

patch-crema-shared-device.py gives every VkInstance of the process the same Crema device. Three things in
ac_ps4_drm.c still took "this device" to mean "this program":

- Quarantine. Crema keeps the newest 96 MB of freed buffers mapped against late GPU writes through stale descriptors.
  patch-crema-release.py gave them back once the device had no queue. The compositor (native/hw_sink_gpu) keeps its
  queue for the whole process, so with a shared device that never happened again. Now each buffer, address range and
  context records its owner, the RADV winsys (one per VkInstance, patch-mesa-instance-winsys.py). Once an owner has no
  context, nothing it freed is held back: each operation runs as soon as its submissions have finished. Programs
  that still have a queue share the 96 MB as before. An owner is only compared, never read: the winsys may be gone.
- GPU hang report. A fence or semaphore wait of more than 2 s reported a hang when the device had unfinished
  submissions. Those can now be another program's, while this wait is for work nobody has submitted yet. The report
  now needs a submission that this wait is for to stay unfinished for 2 s.
- Context ids. They were always 1. Each context now has its own, so that patch-mesa-perf-experiments.py can keep a
  batch of submissions within one context.

Run by tools/vk-h0/build-mesa.sh (VARIANT=wine) after patch-mesa-instance-winsys.py and before
patch-mesa-perf-experiments.py. Usage: patch-crema-shared-programs.py MESA_SRC
"""
import argparse
from pathlib import Path

MARK = '/* OrbisDesk: programs of the shared device */'


def apply(text, edits, what):
    if MARK in text:
        return text
    for old, new in edits:
        if text.count(old) != 1:
            raise ValueError('%s context changed (%d matches): %s' % (what, text.count(old), old[:90]))
        text = text.replace(old, new, 1)
    return text


def patch_crema(text):
    begin = text.find('   const uint64_t done = ps4_completed(dev);\n   unsigned ready = 0;')
    end = text.find('static void\nps4_run_deferred(ac_drm_device *dev)\n{', begin)
    if MARK not in text and (begin < 0 or end < 0):
        raise ValueError('Crema deferred operations context changed')
    return apply(text, [
        ('struct amdgpu_bo {\n   uint32_t handle;\n',
         MARK + '\nstruct amdgpu_bo {\n   const void *pw_owner; /* the RADV winsys that made it; compared, never read */\n'
         '   uint32_t handle;\n'),
        ('struct amdgpu_va {\n   struct ac_drm_device *dev;\n',
         'struct amdgpu_va {\n   const void *pw_owner; /* as amdgpu_bo\'s */\n   struct ac_drm_device *dev;\n'),
        ('      struct amdgpu_va *va;\n   } *deferred;\n',
         '      struct amdgpu_va *va;\n      const void *owner; /* the buffer\'s or address range\'s; NULL: not known */\n'
         '   } *deferred;\n'),
        ('   unsigned pw_contexts; /* RADV\'s contexts (one per queue) not freed yet; none: nothing can submit */\n',
         '   unsigned pw_contexts; /* RADV\'s contexts (one per queue) not freed yet; none: nothing can submit */\n'
         '   struct ps4_pw_ctx {\n      uint32_t id;\n      const void *owner;\n'
         '   } *pw_ctx; /* pw_contexts of them */\n'
         '   unsigned pw_ctx_cap;\n   uint32_t pw_ctx_last_id;\n'),
        ('   va->dev = dev;\n   va->heap = heap;\n',
         '   va->pw_owner = NULL;\n   va->dev = dev;\n   va->heap = heap;\n'),
        ('/* Runs the deferred operations whose submissions have completed, in order. dev->lock held. */\n',
         '''/* Who made a buffer, an address range or a context: called by RADV's winsys right after it did. */
void ac_ps4_bo_set_owner(ac_drm_bo bo, const void *owner);
void
ac_ps4_bo_set_owner(ac_drm_bo bo, const void *owner)
{
   bo.abo->pw_owner = owner;
}

void ac_ps4_va_set_owner(amdgpu_va_handle va, const void *owner);
void
ac_ps4_va_set_owner(amdgpu_va_handle va, const void *owner)
{
   va->pw_owner = owner;
}

void ac_ps4_ctx_set_owner(ac_drm_device *dev, uint32_t ctx_id, const void *owner);
void
ac_ps4_ctx_set_owner(ac_drm_device *dev, uint32_t ctx_id, const void *owner)
{
   simple_mtx_lock(&dev->lock);
   for (unsigned i = 0; i < dev->pw_contexts; i++)
      if (dev->pw_ctx[i].id == ctx_id)
         dev->pw_ctx[i].owner = owner;
   simple_mtx_unlock(&dev->lock);
}

/* No queue of this owner is left, so nothing can write through its stale descriptors (dev->lock held). */
static bool
ps4_pw_owner_idle(ac_drm_device *dev, const void *owner)
{
   if (!dev->pw_contexts)
      return true;
   if (!owner)
      return false;
   for (unsigned i = 0; i < dev->pw_contexts; i++)
      if (dev->pw_ctx[i].owner == owner)
         return false;
   return true;
}

/* Runs the deferred operations whose submissions have completed, in order. dev->lock held. */
'''),
        (text[begin:end], '''   const uint64_t done = ps4_completed(dev);
   /* Only what an owner with a queue freed counts for the quarantine; the rest goes now. One owner's operations
    * stay in order (unmap, free, address range free), and nothing passes one whose owner is not known. */
   const void *last_owner = NULL;
   bool last_idle = ps4_pw_owner_idle(dev, NULL);
   unsigned ready = 0;
   uint64_t held = 0;
   for (; ready < dev->num_deferred && dev->deferred[ready].seq <= done; ready++) {
      struct ps4_deferred *d = &dev->deferred[ready];
      if (d->owner != last_owner) {
         last_owner = d->owner;
         last_idle = ps4_pw_owner_idle(dev, last_owner);
      }
      if (!last_idle && d->op == 'F' && d->bo)
         held += d->bo->size;
   }
   unsigned kept = 0;
   bool blocked = false;
   for (unsigned n = 0; n < ready; n++) {
      struct ps4_deferred *d = &dev->deferred[n];
      if (d->owner != last_owner) {
         last_owner = d->owner;
         last_idle = ps4_pw_owner_idle(dev, last_owner);
      }
      const bool idle = last_idle && !blocked;
      if (!idle && held <= keep) {
         blocked |= !d->owner;
         if (kept != n)
            dev->deferred[kept] = *d;
         kept++;
         continue;
      }
      switch (d->op) {
      case 'U':
         ps4_do_unmap(dev, d->bo, d->handle, d->addr, d->size);
         break;
      case 'F':
         if (d->bo && !idle)
            held -= MIN2(held, d->bo->size);
         ps4_do_free(dev, d->bo);
         break;
      case 'V':
         ps4_do_va_free(d->va);
         break;
      }
   }
   if (kept != ready) {
      memmove(dev->deferred + kept, dev->deferred + ready, (dev->num_deferred - ready) * sizeof(*dev->deferred));
      dev->num_deferred -= ready - kept;
   }
}

'''),
        ('   d.seq = dev->last_seq;\n   if (dev->num_deferred == dev->deferred_cap) {',
         '   d.seq = dev->last_seq;\n   d.owner = d.va ? d.va->pw_owner : d.bo ? d.bo->pw_owner : NULL;\n'
         '   if (dev->num_deferred == dev->deferred_cap) {'),
        ('''   *ctx_id = 1;
   simple_mtx_lock(&dev->lock);
   dev->pw_contexts++; /* OrbisDesk alpha-1 (run-0219) */
''', '''   simple_mtx_lock(&dev->lock);
   if (dev->pw_contexts == dev->pw_ctx_cap) {
      const unsigned cap = MAX2(dev->pw_ctx_cap * 2, 16);
      struct ps4_pw_ctx *bigger = realloc(dev->pw_ctx, cap * sizeof(*bigger));
      if (!bigger) {
         simple_mtx_unlock(&dev->lock);
         return -ENOMEM;
      }
      dev->pw_ctx = bigger;
      dev->pw_ctx_cap = cap;
   }
   if (!++dev->pw_ctx_last_id)
      dev->pw_ctx_last_id = 1;
   *ctx_id = dev->pw_ctx_last_id;
   dev->pw_ctx[dev->pw_contexts++] = (struct ps4_pw_ctx){*ctx_id, NULL}; /* OrbisDesk alpha-1 (run-0219) */
'''),
        ('''   /* OrbisDesk alpha-1 (run-0219): the last queue went, so nothing submits through this device until a new queue
    * comes. The quarantine (kept against stale writes of later submissions) goes: whatever the GPU has finished
    * is given back now. */
''', '''   /* OrbisDesk alpha-1 (run-0219): the last queue of this program (its VkInstance) went, so nothing of it submits
    * until a new queue comes. Its part of the quarantine (kept against stale writes of later submissions) goes:
    * whatever the GPU has finished is given back now, the rest by the next submission, allocation or free. */
'''),
        ('''   if (dev->pw_contexts)
      dev->pw_contexts--;
   uint64_t before = 0, after = 0;
   if (!dev->pw_contexts) {
      before = __atomic_load_n(&dev->bo_bytes, __ATOMIC_RELAXED);
      ps4_run_deferred_ex(dev, 0);
''', '''   const void *owner = NULL;
   for (unsigned i = 0; i < dev->pw_contexts; i++)
      if (dev->pw_ctx[i].id == ctx_id) {
         owner = dev->pw_ctx[i].owner;
         dev->pw_ctx[i] = dev->pw_ctx[--dev->pw_contexts];
         break;
      }
   uint64_t before = 0, after = 0;
   if (ps4_pw_owner_idle(dev, owner)) {
      before = __atomic_load_n(&dev->bo_bytes, __ATOMIC_RELAXED);
      ps4_run_deferred(dev);
'''),
        ('/* Waits on handles/points; `points` NULL = binary. */\n',
         '''/* The unfinished submission that signals this point, 0 when it is finished or nobody has submitted it. */
static uint64_t
ps4_pending_seq(ac_drm_device *dev, struct ps4_syncobj *s, uint64_t point)
{
   uint64_t seq = 0;
   if (!point)
      seq = s->num_points ? s->points[s->num_points - 1].seq : 0;
   else
      for (unsigned i = 0; i < s->num_points; i++)
         if (s->points[i].point >= point && (!seq || s->points[i].seq < seq))
            seq = s->points[i].seq;
   return seq > ps4_completed(dev) ? seq : 0;
}

/* Waits on handles/points; `points` NULL = binary. */
'''),
        ('   int64_t wait_start = 0;\n   for (;;) {\n      unsigned done = 0, first_done = ~0u;\n',
         '   uint64_t pending_seq = 0; /* the oldest unfinished submission this wait is for, and since when */\n'
         '   int64_t pending_since = 0;\n'
         '   int64_t wait_start = 0;\n   for (;;) {\n      unsigned done = 0, first_done = ~0u;\n      uint64_t pending = 0;\n'),
        ('            if (first_done == ~0u)\n               first_done = i;\n         }\n',
         '            if (first_done == ~0u)\n               first_done = i;\n'
         '         } else {\n'
         '            const uint64_t seq = ps4_pending_seq(dev, s, points ? points[i] : 0);\n'
         '            if (seq && (!pending || seq < pending))\n               pending = seq;\n         }\n'),
        ('''      if (!wait_start)
         wait_start = os_time_get_nano();
      else if (os_time_get_nano() - wait_start > 2000000000ll && ps4_completed(dev) < dev->last_seq)
         ps4_report_hang(dev, ps4_completed(dev) + 1);
''', '''      const int64_t wait_now = os_time_get_nano();
      if (!wait_start)
         wait_start = wait_now;
      /* other programs' unfinished submissions say nothing about this wait */
      if (pending != pending_seq) {
         pending_seq = pending;
         pending_since = wait_now;
      } else if (pending && wait_now - pending_since > 2000000000ll) {
         ps4_report_hang(dev, pending);
      }
'''),
    ], 'Crema')


def patch_bo(text):
    va = '''   r = ac_drm_va_range_alloc(ws->dev, amdgpu_gpu_va_range_general, va_size + va_gap_size, virt_alignment, replay_address,
                             &va, &va_handle, va_flags);
   if (r) {
      result = replay_address ? VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
      PS4_FAIL(error_va_alloc);
   }
'''
    if MARK in text:
        return text
    if text.count(va) != 2:  # a virtual (sparse) buffer's and an ordinary one's
        raise ValueError('RADV address range context changed (%d matches)' % text.count(va))
    text = text.replace(va, va + '#ifdef __PS4__\n   ac_ps4_va_set_owner(va_handle, ws);\n#endif\n')
    return apply(text, [
        ('#ifdef __PS4__\nvoid ac_ps4_trace(const char *fmt, ...);\n',
         '#ifdef __PS4__\n' + MARK + '\nvoid ac_ps4_bo_set_owner(ac_drm_bo bo, const void *owner);\n'
         'void ac_ps4_va_set_owner(amdgpu_va_handle va, const void *owner);\nvoid ac_ps4_trace(const char *fmt, ...);\n'),
        ('   uint32_t kms_handle = 0;\n   r = ac_drm_bo_export(ws->dev, buf_handle, amdgpu_bo_handle_type_kms, &kms_handle);\n'
         '   assert(!r);\n\n   r = radv_amdgpu_bo_va_op(ws, kms_handle, 0, size, va, flags, 0, AMDGPU_VA_OP_MAP);\n',
         '#ifdef __PS4__\n   ac_ps4_bo_set_owner(buf_handle, ws);\n#endif\n\n'
         '   uint32_t kms_handle = 0;\n   r = ac_drm_bo_export(ws->dev, buf_handle, amdgpu_bo_handle_type_kms, &kms_handle);\n'
         '   assert(!r);\n\n   r = radv_amdgpu_bo_va_op(ws, kms_handle, 0, size, va, flags, 0, AMDGPU_VA_OP_MAP);\n'),
    ], 'RADV buffer')


def patch_cs(text):
    return apply(text, [
        ('#include "vk_sync_dummy.h"\n',
         '#include "vk_sync_dummy.h"\n\n#ifdef __PS4__\n' + MARK + '\n'
         'void ac_ps4_ctx_set_owner(ac_drm_device *dev, uint32_t ctx_id, const void *owner);\n#endif\n'),
        ('   ctx->ws = ws;\n\n   assert(AMDGPU_HW_IP_NUM',
         '   ctx->ws = ws;\n#ifdef __PS4__\n   ac_ps4_ctx_set_owner(ws->dev, ctx->ctx_handle, ws);\n#endif\n\n'
         '   assert(AMDGPU_HW_IP_NUM'),
    ], 'RADV context')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    source = parser.parse_args().source
    files = [(source / 'src/amd/common/ac_ps4_drm.c', patch_crema),
             (source / 'src/amd/vulkan/winsys/amdgpu/radv_amdgpu_bo.c', patch_bo),
             (source / 'src/amd/vulkan/winsys/amdgpu/radv_amdgpu_cs.c', patch_cs)]
    # every context is checked before anything is written
    for path, text in [(path, patch(path.read_text())) for path, patch in files]:
        path.write_text(text)


if __name__ == '__main__':
    main()
