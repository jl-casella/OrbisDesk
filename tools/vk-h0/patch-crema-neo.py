#!/usr/bin/env python3
"""#354: RADV on a PS4 Pro in Neo mode (docs/PS4_PRO_NEO.md).

Crema's winsys (ac_ps4_drm.c) answers every amdgpu query with the base PS4 GPU: 2 shader engines of 9 CUs and
8 render backends. A Pro running a title with the param.sfo Neo bit has 4 shader engines (SEs). In Neo mode only
(sceKernelIsNeoMode), the winsys reports 4 engines of 9 CUs (36) and 16 render backends, and ac_get_raster_config
gives that Bonaire-class GPU a 4-SE PA_SC_RASTER_CONFIG / _1.
- Engines and CUs: the ps4-linux kernel for CHIP_GLADIUS (the PS4 Pro GPU, gfx_v7_0.c: max_shader_engines 4,
  max_cu_per_sh 9).
- Raster config 0x16000012 / 0x0000002a (AMD's value for 4 SEs of 2 backends, Tonga/Polaris10): one packer of two
  backends per engine and SE_PAIR_XSEL 2, so pixels go to both SE pairs. On hardware (06.67-06.73) ps4-linux's
  0x2a00161a / 0x2e (Hawaii's, 4 backends per engine), and 0x16000012 with SE_PAIR_XSEL 3, lose every other
  64-pixel tile; either SE pair alone draws correctly.
- 16 backends: shadPS4 gives Neo mode 16 depth-counter pairs instead of 8 (video_core/amdgpu/liverpool.cpp,
  num_counter_pairs), so an occlusion query's results take 16 slots.
- Draws: PS4 Multiboot's 4-SE IA_MULTI_VGT_PARAM fix (below), without which every Vulkan draw hangs the GPU.
Tiling (GB_TILE_MODE, GB_ADDR_CONFIG) stays the base PS4's: ps4-linux uses the same tables for both chips.
A base PS4, and a Pro outside Neo mode, keep today's answers. Idempotent; usage: patch-crema-neo.py MESA_SRC
"""
import pathlib, sys

mesa = pathlib.Path(sys.argv[1])
MARK = '/* #354 neo */'


def patch(path, edits):
    text = path.read_text()
    if MARK in text:
        return
    for old, new in edits:
        if text.count(old) != 1:
            raise SystemExit(f'{path}: expected one {old!r}, found {text.count(old)}')
        text = text.replace(old, new)
    path.write_text(text)


helper = MARK + r'''
/* #354: a PS4 Pro running this title in Neo mode: 4 shader engines, 16 render backends (patch-crema-neo.py) */
int sceKernelIsNeoMode(void);
static int
ps4_neo(void)
{
   static int neo = -1;
   if (neo < 0) {
      neo = sceKernelIsNeoMode() == 1;
      if (neo)
         fprintf(stderr, "radv/ps4: neo mode: 4 shader engines, 36 CUs, 16 render backends, "
                 "raster config 0x16000012/0x2a\n");
   }
   return neo;
}

int
ac_drm_query_gpu_info('''

patch(mesa / 'src/amd/common/ac_ps4_drm.c', [
    ('\nint\nac_drm_query_gpu_info(', '\n' + helper),
    ('   info->cu_bitmap[1][0] = 0x1ff;\n',
     '   info->cu_bitmap[1][0] = 0x1ff;\n'
     '   if (ps4_neo()) {\n'
     '      info->num_shader_engines = 4;\n'
     '      info->rb_pipes = 16;\n'
     '      info->enabled_rb_pipes_mask = 0xffff;\n'
     '      info->cu_bitmap[2][0] = info->cu_bitmap[3][0] = 0x1ff;\n'
     '   }\n'),
    ('   d->num_rb_pipes = 8;\n',
     '   d->num_rb_pipes = 8;\n'
     '   if (ps4_neo()) {\n'
     '      d->num_shader_engines = 4;\n'
     '      d->cu_active_number = 36;\n'
     '      d->cu_bitmap[2][0] = d->cu_bitmap[3][0] = 0x1ff;\n'
     '      d->num_rb_pipes = 16;\n'
     '      d->enabled_rb_pipes_mask = 0xffff;\n'
     '   }\n'),
])

patch(mesa / 'src/amd/common/ac_gpu_info.c', [
    ('   unsigned raster_config, raster_config_1, se_tile_repeat;\n\n   switch (info->family) {\n',
     '   unsigned raster_config, raster_config_1, se_tile_repeat;\n\n'
     '   ' + MARK + '\n'
     '   /* #354: the PS4 Pro GPU in Neo mode (the winsys reports a Bonaire with 4 SEs): one packer of 2 RBs per SE, both SE pairs */\n'
     '   if (info->family == CHIP_BONAIRE && info->max_se == 4) {\n'
     '      raster_config = 0x16000012;\n'
     '      raster_config_1 = 0x0000002a;\n'
     '   } else\n'
     '   switch (info->family) {\n'),
])

# The 4-SE draw fixes of PS4 Multiboot's patches/mesa/0004-gladius-4se-ia-multi-vgt-param.patch (blue0x1/ps4-multiboot):
# with all 4 shader engines on, every draw with a pixel shader hangs the gfx ring when IA_MULTI_VGT_PARAM is written
# only to its context register; Sony's Neo-mode init writes the uconfig copy (SET_UCONFIG_REG 0x40000258), which is the
# one the GPU uses. Both copies get the same value. Plus Hawaii's 4-SE IA and streamout workarounds.
NEO = '(gpu_info->family == CHIP_BONAIRE && gpu_info->max_se == 4)'
patch(mesa / 'src/amd/vulkan/radv_cmd_buffer.c', [
    ('      if (gpu_info->family == CHIP_HAWAII) {\n         if (instanced_draw || indirect_draw)\n',
     '      ' + MARK + '\n'
     '      /* #354: PS4 Pro in Neo mode, a 4-SE GFX7 like Hawaii */\n'
     '      if (' + NEO + ' && (instanced_draw || indirect_draw))\n'
     '         wd_switch_on_eop = true;\n'
     '      if (gpu_info->family == CHIP_HAWAII) {\n         if (instanced_draw || indirect_draw)\n'),
    ('          (gpu_info->family == CHIP_HAWAII ||\n           (gpu_info->gfx_level == GFX8 &&',
     '          (gpu_info->family == CHIP_HAWAII || ' + NEO + ' ||\n           (gpu_info->gfx_level == GFX8 &&'),
    ('      if (gpu_info->family == CHIP_HAWAII && ia_switch_on_eoi) {',
     '      if ((gpu_info->family == CHIP_HAWAII || ' + NEO + ') && ia_switch_on_eoi) {'),
    ('      } else if (gpu_info->gfx_level >= GFX7) {\n'
     '         radeon_set_context_reg_idx(R_028AA8_IA_MULTI_VGT_PARAM, 1, ia_multi_vgt_param);\n',
     '      } else if (gpu_info->gfx_level >= GFX7) {\n'
     '         /* #354: PS4 Pro in Neo mode reads the uconfig copy, as Sony writes it */\n'
     '         if (' + NEO + ')\n'
     '            radeon_set_uconfig_reg_idx(&pdev->info, R_030960_IA_MULTI_VGT_PARAM, 4, ia_multi_vgt_param);\n'
     '         radeon_set_context_reg_idx(R_028AA8_IA_MULTI_VGT_PARAM, 1, ia_multi_vgt_param);\n'),
    ('       (gpu_info->family == CHIP_HAWAII || gpu_info->family == CHIP_TONGA || gpu_info->family == CHIP_FIJI)) {',
     '       (gpu_info->family == CHIP_HAWAII || ' + NEO + ' || gpu_info->family == CHIP_TONGA ||\n'
     '        gpu_info->family == CHIP_FIJI)) {'),
])
print('patch-crema-neo: applied')
