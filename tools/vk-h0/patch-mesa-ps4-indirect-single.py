#!/usr/bin/env python3
"""OrbisDesk 07.51: indirect draws as one DRAW_(INDEX_)INDIRECT packet each, never the _MULTI packets.

ULTRAKILL (07.50 run-0931, RADV_DEBUG=hang) stopped the GPU on its first DRAW_INDEX_INDIRECT_MULTI: the trace
point before it was reached, the one after it never was. RADV uses the _MULTI packets whenever an indirect draw
has more than one draw or its vertex shader reads the draw index. On a GFX7 GPU they need recent CP firmware
(radeonsi's has_draw_indirect_multi: PFP 211 / ME 173), and Crema's ac_drm_query_firmware_version answers
"recent CIK microcode" for every query; the PS4's CP runs Sony's firmware. PS4 titles draw with
DRAW_INDEX_INDIRECT (GNM's drawIndexIndirect).

So, without a count buffer, radv_cs_emit_indirect_draw_packet emits for each draw i: the draw index into its
user SGPR (SET_SH_REG, when the shader reads it) and a DRAW_(INDEX_)INDIRECT whose data offset is i * stride
from the INDIRECT_BASE the caller set. Draws with a count buffer (vkCmdDraw*IndirectCount) keep the _MULTI
packet: the count is only known on the GPU.

Run by tools/vk-h0/build-mesa.sh (VARIANT=wine).
"""
import argparse, pathlib, sys
parser = argparse.ArgumentParser(); parser.add_argument('mesa', type=pathlib.Path)
path = parser.parse_args().mesa / 'src/amd/vulkan/radv_cmd_buffer.c'
text = path.read_text()
marker = '/* OrbisDesk 07.51: no _INDIRECT_MULTI */'
if marker in text:
    sys.exit(0)
old = '''   radeon_begin(cs);

   if (draw_count == 1 && !count_va && !draw_id_enable) {
      radeon_emit(PKT3(indexed ? PKT3_DRAW_INDEX_INDIRECT : PKT3_DRAW_INDIRECT, 3, predicating));'''
new = '''   ''' + marker + '''
   if (!count_va && (draw_count != 1 || draw_id_enable)) {
      for (uint32_t first = 0; first < draw_count; first += 256) {
         const uint32_t n = MIN2(draw_count - first, 256);
         radeon_check_space(device->ws, cs->b, n * 9);
         radeon_begin(cs);
         for (uint32_t i = first; i < first + n; i++) {
            if (draw_id_enable) {
               radeon_emit(PKT3(PKT3_SET_SH_REG, 1, 0));
               radeon_emit(draw_id_reg);
               radeon_emit(i);
            }
            radeon_emit(PKT3(indexed ? PKT3_DRAW_INDEX_INDIRECT : PKT3_DRAW_INDIRECT, 3, predicating));
            radeon_emit(i * stride);
            radeon_emit(vertex_offset_reg);
            radeon_emit(start_instance_reg);
            radeon_emit(di_src_sel);
         }
         radeon_end();
      }
      radv_gfx12_emit_wa(device, &cmd_buffer->state, cs);
      cmd_buffer->state.uses_draw_indirect = true;
      return;
   }

   radeon_begin(cs);

   if (draw_count == 1 && !count_va && !draw_id_enable) {
      radeon_emit(PKT3(indexed ? PKT3_DRAW_INDEX_INDIRECT : PKT3_DRAW_INDIRECT, 3, predicating));'''
if text.count(old) != 1:
    sys.exit(f'patch-mesa-ps4-indirect-single: anchor found {text.count(old)} times')
path.write_text(text.replace(old, new))
