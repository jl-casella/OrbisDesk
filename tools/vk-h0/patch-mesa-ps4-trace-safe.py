#!/usr/bin/env python3
"""OrbisDesk 07.54: RADV_PS4_TRACE's flight recorder survives a device being destroyed.

With RADV_PS4_TRACE, radv_device.c hands the winsys the GPU address of the device's trace id
(trace_bo, radv_trace_data.primary_id), and ps4_progress_thread reads it every 500 us. The address
was never taken back: radv_finish_trace freed trace_bo and the thread went on reading it. Queen's
Domain (07.53 run-0937) creates and destroys Vulkan devices at start; the thread faulted reading
0x55fffb4000 (ps4_progress_thread, err=4), and earlier titles crashed the same way at exit.

1. ac_ps4_drm.c: ac_ps4_clear_trace_va(va) forgets the address if it is still the one in use (a
   later device may have set its own), then waits 2 ms so a read already started ends first. The
   thread reads the pointer once and checks the page is mapped before it reads the id.
2. radv_debug.c: radv_finish_trace calls it before trace_bo is destroyed.

Run by tools/vk-h0/build-mesa.sh (VARIANT=wine).
"""
import argparse, pathlib, sys
parser = argparse.ArgumentParser(); parser.add_argument('mesa', type=pathlib.Path)
mesa = parser.parse_args().mesa
marker = '/* OrbisDesk 07.54: trace va taken back */'

def patch(rel, old, new):
    path = mesa / rel
    text = path.read_text()
    if new in text:
        return
    if text.count(old) != 1:
        sys.exit('patch-mesa-ps4-trace-safe: unexpected context in %s: %s' % (rel, old[:60]))
    path.write_text(text.replace(old, new, 1))

patch('src/amd/common/ac_ps4_drm.c', '''void
ac_ps4_set_trace_va(uint64_t va)
{
   ps4_trace_id = (volatile const uint32_t *)(uintptr_t)va;
}
''', '''void
ac_ps4_set_trace_va(uint64_t va)
{
   ps4_trace_id = (volatile const uint32_t *)(uintptr_t)va;
}

''' + marker + '''
void ac_ps4_clear_trace_va(uint64_t va);
void
ac_ps4_clear_trace_va(uint64_t va)
{
   if (ps4_trace_id != (volatile const uint32_t *)(uintptr_t)va)
      return;
   ps4_trace_id = NULL;
   sceKernelUsleep(2000); /* a read the progress thread already started ends first */
}
''')

patch('src/amd/common/ac_ps4_drm.c', '''      const uint32_t trace = ps4_trace_id ? *ps4_trace_id : 0;''',
'''      volatile const uint32_t *trace_id = ps4_trace_id; ''' + marker + '''
      const uint32_t trace = trace_id && ps4_mapped((const void *)trace_id, 4) ? *trace_id : 0;''')

patch('src/amd/vulkan/radv_debug.c', '''   if (unlikely(device->trace_bo)) {
      ws->buffer_make_resident(ws, device->trace_bo, false);''', '''   if (unlikely(device->trace_bo)) {
#ifdef __PS4__
      ''' + marker + '''
      extern void ac_ps4_clear_trace_va(uint64_t va);
      ac_ps4_clear_trace_va(radv_buffer_get_va(device->trace_bo) + offsetof(struct radv_trace_data, primary_id));
#endif
      ws->buffer_make_resident(ws, device->trace_bo, false);''')
