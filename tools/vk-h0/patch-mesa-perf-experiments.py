#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Independent runtime experiments, applied to the pinned Mesa/Crema tree after existing fixes.

No commands, barriers, fences or cache-key inputs are removed. All new paths default off.
The uploader experiment uses RADV's existing upload allocator and copy implementation.
"""
import argparse
from pathlib import Path
import shutil
import hashlib
import json

ROOT = Path(__file__).resolve().parents[2]
MARK = 'OrbisDesk performance experiments v1'


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Unexpected performance experiment context: ' + old[:100])
    return text.replace(old, new, 1)


SUBMIT = r'''static void *
ps4_submit_thread(void *arg)
{
   (void)arg;
   ps4_boost_thread();
   int64_t last_done = 0;
   for (;;) {
      pthread_mutex_lock(&ps4_job_lock);
      while (ps4_job_head == ps4_job_tail)
         pthread_cond_wait(&ps4_job_ready, &ps4_job_lock);
      struct ps4_job *job = &ps4_jobs[ps4_job_head % PS4_JOB_RING];
      /* Opportunistic only: no timer and no delay to collect more work. Every original IB,
       * timestamp, EOP and user fence remains in order. Never cross a flip, a device or a
       * context: every program shares one device (patch-crema-shared-device.py). */
      unsigned jobs = 1, ibs = job->num_ibs;
      void *dcb[68]; uint32_t sizes[68];
      void **commands = job->dcb; uint32_t *command_sizes = job->dcb_sizes;
      if (pw_exp_enabled(PW_EXP_SUBMIT_BATCH) && !job->flip) {
         memcpy(dcb, job->dcb, ibs * sizeof(dcb[0]));
         memcpy(sizes, job->dcb_sizes, ibs * sizeof(sizes[0]));
         commands = dcb; command_sizes = sizes;
         while (jobs < 8 && jobs < ps4_job_tail - ps4_job_head) {
            const struct ps4_job *next = &ps4_jobs[(ps4_job_head + jobs) % PS4_JOB_RING];
            if (next->flip || next->dev != job->dev || next->ctx_id != job->ctx_id || next->num_ibs > 64 || ibs > 64 - next->num_ibs)
               break;
            memcpy(dcb + ibs, next->dcb, next->num_ibs * sizeof(dcb[0]));
            memcpy(sizes + ibs, next->dcb_sizes, next->num_ibs * sizeof(sizes[0]));
            ibs += next->num_ibs; jobs++;
         }
      }
      pthread_mutex_unlock(&ps4_job_lock);
      ac_drm_device *dev = job->dev;
      void *ccb[68] = {0}; uint32_t ccb_sizes[68] = {0};
      uint64_t start = pw_exp_clock();
      int r;
      if (job->flip)
         r = dev->submit_and_flip(ibs, commands, command_sizes, ccb, ccb_sizes, job->video, job->buffer, job->mode, job->arg);
      else
         r = dev->submit(ibs, commands, command_sizes, ccb, ccb_sizes);
      uint64_t end = start ? pw_exp_clock() : 0;
      pw_exp_event(PW_EXP_GNM, jobs, end >= start ? end - start : 0);
      for (unsigned i = 0; i < jobs; i++) {
         const struct ps4_job *logical = &ps4_jobs[(ps4_job_head + i) % PS4_JOB_RING];
         pw_exp_event(PW_EXP_QUEUE, logical->num_ibs,
                      start && start >= logical->queued_ns ? start - logical->queued_ns : 0);
         if (!logical->flip) pw_gpu_record(dev, logical->seq, r);
      }
      const int64_t now = os_time_get_nano();
      if (job->flip || now - last_done >= 4000000) {
         dev->submit_done(); last_done = now;
      }
      if (r) {
         static unsigned logged;
         if (logged++ < 8)
            ps4_log("radv/ps4: GNM submit error=%#x jobs=%u first_seq=%llu\n", r, jobs,
                    (unsigned long long)job->seq);
         /* Retain Crema's existing failure policy for EACH logical submission. */
         for (unsigned i = 0; i < jobs; i++)
            ps4_fence_at_least(dev, ps4_jobs[(ps4_job_head + i) % PS4_JOB_RING].seq);
      }
      pthread_mutex_lock(&ps4_job_lock);
      ps4_job_head += jobs;
      if (jobs > 1) pthread_cond_broadcast(&ps4_job_space);
      else pthread_cond_signal(&ps4_job_space);
      pthread_mutex_unlock(&ps4_job_lock);
   }
   return NULL;
}

'''


def patch_winsys(text):
    if MARK in text:
        return text
    text = '#include "pw_perf_experiments.h"\n/* ' + MARK + ' */\n' + text
    text = replace(text, '   uint64_t seq;\n   int video;', '   uint64_t seq;\n   uint64_t queued_ns;\n   uint32_t ctx_id;\n   int video;')
    text = replace(text, '   job.flip = false;\n', '   job.flip = false;\n   job.ctx_id = ctx_id;\n')
    start = text.index('static void *\nps4_submit_thread(void *arg)')
    end = text.index('/* Queues a submission', start)
    original = text[start:end]
    # Refuse a different backend, including a missing title-wide GPU recorder.
    for required in ('pw_gpu_record(dev, job->seq, r);', 'ps4_job_head++;', 'dev->submit(job->num_ibs'):
        if required not in original:
            raise ValueError('Unexpected submit thread: missing ' + required)
    text = text[:start] + SUBMIT + text[end:]
    text = replace(text, '   ps4_jobs[ps4_job_tail % PS4_JOB_RING] = *job;',
                   '   pw_exp_event(PW_EXP_SUBMIT, job->num_ibs, 0);\n'
                   '   ps4_jobs[ps4_job_tail % PS4_JOB_RING] = *job;\n'
                   '   ps4_jobs[ps4_job_tail % PS4_JOB_RING].queued_ns = pw_exp_clock();')
    # HOST_CACHED is not removed from any Vulkan type: only small explicitly USWC GTT allocations
    # can use the already-supported coherent Onion path. VRAM/images in VRAM keep Garlic.
    text = replace(text, '   const int type = (req->preferred_heap & AMDGPU_GEM_DOMAIN_VRAM) ||',
                   '   int type = (req->preferred_heap & AMDGPU_GEM_DOMAIN_VRAM) ||')
    text = replace(text, '   bo->write_combined = type == PS4_WC_GARLIC;',
                   '   if (pw_exp_enabled(PW_EXP_UPLOAD_ONION) && bo->size <= 256 * 1024 &&\n'
                   '       (req->preferred_heap & AMDGPU_GEM_DOMAIN_GTT) &&\n'
                   '       !(req->preferred_heap & AMDGPU_GEM_DOMAIN_VRAM) &&\n'
                   '       (req->flags & AMDGPU_GEM_CREATE_CPU_GTT_USWC)) {\n'
                   '      type = PS4_WB_ONION; pw_exp_event(PW_EXP_ONION, bo->size, 0);\n'
                   '   }\n'
                   '   pw_exp_event(PW_EXP_ALLOC, bo->size, 0);\n'
                   '   bo->write_combined = type == PS4_WC_GARLIC;')
    # Keep original timeout/error predicates. Spin at most 20 us before the original parker.
    text = replace(text, '   const int64_t start = os_time_get_nano();\n   bool reported = false;',
                   '   const int64_t start = os_time_get_nano();\n'
                   '   const uint64_t exp_start = pw_exp_clock();\n'
                   '   const bool exp_spin = pw_exp_enabled(PW_EXP_WAIT_SPIN);\n'
                   '   bool reported = false;')
    old = '      if (++spins > 64)\n         ps4_sleep(dev);'
    if text.count(old) != 2:
        raise ValueError('Unexpected wait loop count')
    # first is sequence wait; second uses wait_start (initialized on first unsuccessful test).
    text = text.replace(old, '      if (exp_spin) {\n'
                       '         if (now - start >= 20000) ps4_sleep(dev); else _mm_pause();\n'
                       '      } else if (++spins > 64) ps4_sleep(dev);', 1)
    text = replace(text, '   if (spins) {\n      const int64_t end = os_time_get_nano();',
                   '   if (exp_start) pw_exp_event(PW_EXP_WAIT, 1, pw_exp_clock() - exp_start);\n'
                   '   if (spins || exp_spin) {\n      const int64_t end = os_time_get_nano();')
    text = replace(text, '   int64_t wait_start = 0;\n   for (;;) {',
                   '   int64_t wait_start = 0;\n'
                   '   const bool exp_spin = pw_exp_enabled(PW_EXP_WAIT_SPIN);\n'
                   '   for (;;) {')
    text = text.replace(old, '      if (exp_spin) {\n'
                       '         if (os_time_get_nano() - wait_start >= 20000) ps4_sleep(dev); else _mm_pause();\n'
                       '      } else if (++spins > 64) ps4_sleep(dev);', 1)
    return text


def patch_buffer(text):
    if MARK in text:
        return text
    text = '#ifdef __PS4__\n#include "pw_perf_experiments.h"\n#endif\n/* ' + MARK + ' */\n' + text
    old = '''      radv_copy_memory(cmd_buffer, src_va, dst_va, region->size, src_copy_flags, dst_copy_flags);'''
    new = '''      uint64_t copy_size = region->size;
#ifdef __PS4__
      unsigned merged = 1;
      /* Preserve input order, unknown extension chains and same-buffer copies. */
      if (pw_exp_enabled(PW_EXP_COPY_COALESCE) && !pCopyBufferInfo->pNext && !region->pNext &&
          pCopyBufferInfo->srcBuffer != pCopyBufferInfo->dstBuffer) {
         while (r + 1 < pCopyBufferInfo->regionCount) {
            const VkBufferCopy2 *next = &pCopyBufferInfo->pRegions[r + 1];
            if (next->pNext || copy_size > UINT64_MAX - region->srcOffset ||
                copy_size > UINT64_MAX - region->dstOffset || next->size > UINT64_MAX - copy_size ||
                next->srcOffset != region->srcOffset + copy_size ||
                next->dstOffset != region->dstOffset + copy_size) break;
            copy_size += next->size; r++; merged++;
         }
      }
      pw_exp_event(PW_EXP_COPY, copy_size, 0);
      pw_exp_event(PW_EXP_REGIONS, merged, 0);
#endif
      radv_copy_memory(cmd_buffer, src_va, dst_va, copy_size, src_copy_flags, dst_copy_flags);'''
    text = replace(text, old, new)
    text = replace(text, '   if (size < RADV_BUFFER_UPDATE_THRESHOLD && cmd_buffer->qf != RADV_QUEUE_TRANSFER) {',
                   '#ifdef __PS4__\n'
                   '   pw_exp_event(PW_EXP_UPDATE, size, 0);\n'
                   '   if (!pw_exp_enabled(PW_EXP_STREAM_UPDATES) &&\n'
                   '#else\n   if (\n#endif\n'
                   '       size < RADV_BUFFER_UPDATE_THRESHOLD && cmd_buffer->qf != RADV_QUEUE_TRANSFER) {')
    return text


def patch_commands(text):
    if MARK in text:
        return text
    import re
    match = re.search(r'radv_CmdPipelineBarrier2\(VkCommandBuffer commandBuffer,\s*const VkDependencyInfo \*pDependencyInfo\)\s*\{', text)
    if not match:
        raise ValueError('Unexpected pipeline barrier signature')
    text = text[:match.end()] + '''
#ifdef __PS4__
   /* Counts API barrier entries, not hardware cache flushes or measured GPU stall time. */
   pw_exp_event(PW_EXP_BARRIER, (uint64_t)pDependencyInfo->memoryBarrierCount +
                pDependencyInfo->bufferMemoryBarrierCount + pDependencyInfo->imageMemoryBarrierCount, 0);
#endif
''' + text[match.end():]
    return '#ifdef __PS4__\n#include "pw_perf_experiments.h"\n#endif\n/* ' + MARK + ' */\n' + text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--proof', type=Path, help='after ninja succeeds, record library and input hashes without repatching')
    args = parser.parse_args()
    if args.proof:
        sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
        inputs=('tools/vk-h0/patch-mesa-perf-experiments.py','tools/vk-h0/patch-mesa-pipeline-switch.py','tools/vk-h0/patch-mesa-raster-8rb.py','platform/ps4/pw_perf_experiments.h')
        libraries=('src/amd/common/libamd_common.a','src/amd/vulkan/libvulkan_radeon.a')
        for name in ('src/amd/common/ac_ps4_drm.c','src/amd/vulkan/meta/radv_meta_buffer.c','src/amd/vulkan/radv_cmd_buffer.c'):
            if MARK not in (args.source/name).read_text():raise SystemExit('Missing experiment patch in '+name)
        proof={'schema':1,'inputs':{n:sha(ROOT/n) for n in inputs},
               'libraries':{n:sha(args.proof/n) for n in libraries}}
        (args.proof/'performance-experiments.json').write_text(json.dumps(proof,indent=2)+'\n')
        return
    files = [(args.source/'src/amd/common/ac_ps4_drm.c', patch_winsys),
             (args.source/'src/amd/vulkan/meta/radv_meta_buffer.c', patch_buffer),
             (args.source/'src/amd/vulkan/radv_cmd_buffer.c', patch_commands)]
    # Validate every transformation before mutating either input.
    output = [(p, patch(p.read_text())) for p, patch in files]
    shutil.copyfile(ROOT/'platform/ps4/pw_perf_experiments.h', args.source/'include/pw_perf_experiments.h')
    for path, text in output:
        path.write_text(text)
    print('Applied runtime performance experiments (all defaults off)')


if __name__ == '__main__':
    main()
