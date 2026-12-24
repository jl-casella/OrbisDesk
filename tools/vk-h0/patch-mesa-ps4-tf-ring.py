#!/usr/bin/env python3
"""OrbisDesk 07.63: memory behind the PS4's fixed tessellation factor ring.

Queen's Domain (07.62 flight recorder, run 2026-12-24): the console went down (CE-36329-3) right after
submission 1289, the first of the run to set up the tessellation rings and the first with tessellated
draws (VGT_SHADER_STAGES_EN with LS/HS). RADV places the factor ring in its own buffer and points
VGT_TF_MEMORY_BASE at it from the command stream; every address in that submission was inside a mapped
buffer. On the PS4 the factor ring has a fixed system address that a title maps memory at
(sceGnmGetTheTessellationFactorRingBufferBaseAddress); if the hardware writes the factors there, nothing
is mapped and the GPU faults, which takes the whole console down.

At device start the winsys asks GNM for that address, logs it, and maps GPU-writable memory there once
per process (512 KiB, or 128 KiB if that fails). The flight recorder's progress thread logs once when
anything appears in it, so a run says whether the hardware uses it.

Run by tools/vk-h0/build-mesa.sh (VARIANT=wine).
"""
import argparse, pathlib, sys
parser = argparse.ArgumentParser(); parser.add_argument('mesa', type=pathlib.Path)
mesa = parser.parse_args().mesa
marker = '/* OrbisDesk 07.63: fixed TF ring */'

touched = set()

def patch(rel, old, new):
    path = mesa / rel
    text = path.read_text()
    if new in text or (path not in touched and 'fixed TF ring */' in text):
        return  # this run's own edit, or a file an earlier run patched
    touched.add(path)
    if text.count(old) != 1:
        sys.exit('patch-mesa-ps4-tf-ring: unexpected context in %s: %s' % (rel, old[:60]))
    path.write_text(text.replace(old, new, 1))

F = 'src/amd/common/ac_ps4_drm.c'
patch(F, '''static int ps4_progress_fd = -1;
''', '''static int ps4_progress_fd = -1;
static volatile const uint32_t *ps4_tf_ring; ''' + marker + '''
static size_t ps4_tf_ring_size;
''')
patch(F, '''static void *
ps4_map_new(size_t size, int type, int prot, off_t *phys_out)
{''', marker + '''
static void
ps4_map_tf_ring(int gnm_module)
{
   static bool done;
   if (done)
      return;
   done = true;
   void *(*get)(void) = NULL;
   if (sceKernelDlsym(gnm_module, "sceGnmGetTheTessellationFactorRingBufferBaseAddress", (void **)&get) || !get) {
      ps4_log("radv/ps4: tf ring: sceGnmGetTheTessellationFactorRingBufferBaseAddress missing\\n");
      return;
   }
   void *const base = get();
   static const size_t sizes[] = {0x80000, 0x20000};
   for (unsigned i = 0; i < ARRAY_SIZE(sizes); i++) {
      off_t phys;
      if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), sizes[i], PS4_PAGE, PS4_WB_ONION, &phys))
         continue;
      void *addr = base;
      const int r = sceKernelMapDirectMemory(&addr, sizes[i], PS4_PROT_CPU_RW | PS4_PROT_GPU_RW, 0x10 /* MAP_FIXED */,
                                             phys, PS4_PAGE);
      if (r || addr != base) {
         ps4_log("radv/ps4: tf ring: map %#zx at %p failed (%#x, got %p)\\n", sizes[i], base, r, addr);
         if (!r)
            sceKernelMunmap(addr, sizes[i]);
         sceKernelReleaseDirectMemory(phys, sizes[i]);
         continue;
      }
      memset(addr, 0, sizes[i]);
      ps4_tf_ring = (volatile const uint32_t *)addr;
      ps4_tf_ring_size = sizes[i];
      ps4_log("radv/ps4: tf ring: GNM's fixed address %p, %#zx bytes mapped\\n", base, sizes[i]);
      return;
   }
   ps4_log("radv/ps4: tf ring: GNM's fixed address %p, nothing mapped\\n", base);
}

static void *
ps4_map_new(size_t size, int type, int prot, off_t *phys_out)
{''')
patch(F, '''   ps4_fault_dev = dev; /* the last device created is the one in use */
   ps4_start_flight_recorder(dev);
''', '''   ps4_fault_dev = dev; /* the last device created is the one in use */
   ps4_start_flight_recorder(dev);
   ps4_map_tf_ring(dev->gnm_module); ''' + marker + '''
''')
patch(F, '''      const int64_t now = os_time_get_nano();
      if (done == last_done && trace == last_trace)''', '''      const int64_t now = os_time_get_nano();
      { ''' + marker + '''
         static bool tf_seen;
         if (!tf_seen && ps4_tf_ring) {
            for (size_t w = 0; w < 1024 && !tf_seen; w++)
               tf_seen = ps4_tf_ring[w] != 0;
            if (tf_seen)
               ps4_log("radv/ps4: tf ring: the GPU wrote at GNM's fixed address\\n");
         }
      }
      if (done == last_done && trace == last_trace)''')

# 07.64: when the fixed ring is mapped, RADV uses it as its factor ring too: VGT_TF_MEMORY_BASE in the
# command stream and the ring descriptor the hull shaders write through both name it, so the factors are
# written and read in the same place whichever address the hardware honours.
marker = '/* OrbisDesk 07.64: RADV uses the fixed TF ring */'
patch(F, '''static volatile const uint32_t *ps4_tf_ring; /* OrbisDesk 07.63: fixed TF ring */
''', '''static volatile const uint32_t *ps4_tf_ring; /* OrbisDesk 07.63: fixed TF ring */
uint64_t ac_ps4_tf_ring_va; ''' + marker + '''
''')
patch(F, '''      ps4_tf_ring = (volatile const uint32_t *)addr;
      ps4_tf_ring_size = sizes[i];
''', '''      ps4_tf_ring = (volatile const uint32_t *)addr;
      ps4_tf_ring_size = sizes[i];
      ac_ps4_tf_ring_va = (uint64_t)(uintptr_t)addr; ''' + marker + '''
''')
patch('src/amd/common/ac_cmdbuf_cp.c', '''   const uint64_t va = attr_ring_va + info->tess_offchip_ring_size;
   uint32_t tf_ring_size = info->tess_factor_ring_size / 4;
''', '''   extern uint64_t ac_ps4_tf_ring_va; ''' + marker + '''
   const uint64_t va = ac_ps4_tf_ring_va && info->tess_factor_ring_size <= 0x20000
                          ? ac_ps4_tf_ring_va : attr_ring_va + info->tess_offchip_ring_size;
   uint32_t tf_ring_size = info->tess_factor_ring_size / 4;
''')
patch('src/amd/vulkan/radv_queue.c', '''   const uint64_t va = radv_buffer_get_va(bo) + offset;
   const struct ac_buffer_state ac_state = {''', '''   extern uint64_t ac_ps4_tf_ring_va; ''' + marker + '''
   const uint64_t va = ac_ps4_tf_ring_va && pdev->info.tess_factor_ring_size <= 0x20000 && offset &&
                             offset == pdev->info.tess_offchip_ring_size && ring_size == pdev->info.tess_factor_ring_size
                          ? ac_ps4_tf_ring_va : radv_buffer_get_va(bo) + offset;
   const struct ac_buffer_state ac_state = {''')
