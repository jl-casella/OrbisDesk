#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""RADV: a graphics pipeline switch rebinds and emits only the shaders that change (experiment pipe_switch, off).

RADV binds every shader again on each pipeline switch, writes all their registers again, and marks every descriptor
set and push constant dirty, even when both pipelines have the same shader objects. All of that is CPU time of the
thread that records the draws.

Derived from ps4-kit's Mesa patches 0028 and 0032 (Copyright (c) 2026 ShiroKlein, MIT; commit
db81d192153e757b9e816572f559561dc851dcc7), rewritten for this tree with these differences:
- Runtime switch PW_EXP_PIPE_SWITCH; off, the original path runs.
- The shaders before the fragment shader are kept all together or not at all, and never with tessellation, task or
  mesh shaders: some of their state depends on their neighbours.
- A fragment shader with a PS_STATE argument is bound again when the stages before it change. When it stays, its
  PS_STATE is sent again anyway: it also holds state of the pipeline, such as the sample shading rate.
- Push constants and descriptor sets are kept only when both pipelines lay them out alike.
- The first switch after secondary command buffers binds everything: they leave other values in the registers.

With tracing on, `pipe` counts pipeline switches (work: every shader the same) and `pipe_part` those that keep only
the stages before the fragment shader (work 0) or only the fragment shader (work 1), whether or not the switch is on.

Run by build-mesa.sh (VARIANT=wine) after patch-mesa-perf-experiments.py. Usage: patch-mesa-pipeline-switch.py MESA_SRC
"""
from pathlib import Path
import sys

MARK = 'OrbisDesk pipeline switch v2'

HELPER = '''/* ''' + MARK + ''' (patch-mesa-pipeline-switch.py; derived from ps4-kit, Copyright (c) 2026 ShiroKlein, MIT) */
#define PW_PIPE_PRE_RAST (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_GEOMETRY_BIT)

/* The stages of <next> whose bind and registers can stay as <previous> left them: the fragment shader, and the
 * stages before it as one group. */
static VkShaderStageFlags
pw_pipe_kept_stages(const struct radv_graphics_pipeline *previous, const struct radv_graphics_pipeline *next)
{
   const VkShaderStageFlags fs_bit = VK_SHADER_STAGE_FRAGMENT_BIT;
   const VkShaderStageFlags then = previous->active_stages & RADV_GRAPHICS_STAGE_BITS;
   const VkShaderStageFlags now = next->active_stages & RADV_GRAPHICS_STAGE_BITS;
   const VkShaderStageFlags pre = now & ~fs_bit;
   const struct radv_shader *ps = next->base.shaders[MESA_SHADER_FRAGMENT];
   VkShaderStageFlags kept = 0;

   if (pre && pre == (then & ~fs_bit) && !(pre & ~PW_PIPE_PRE_RAST) &&
       previous->base.gs_copy_shader == next->base.gs_copy_shader) {
      kept = pre;
      radv_foreach_stage (s, pre) {
         const struct radv_shader *shader = next->base.shaders[s];
         if (!shader || shader != previous->base.shaders[s] || shader->info.merged_shader_compiled_separately ||
             (s == MESA_SHADER_VERTEX && shader->info.vs.has_prolog))
            kept = 0;
      }
   }

   if ((now & then & fs_bit) && ps && ps == previous->base.shaders[MESA_SHADER_FRAGMENT] && !ps->info.ps.has_epilog &&
       (kept || radv_get_user_sgpr_info(ps, AC_UD_PS_STATE)->sgpr_idx == -1))
      kept |= fs_bit;

   return kept;
}

/* Every graphics shader of <next> stays, and <previous> had no other. */
static bool
pw_pipe_all_kept(const struct radv_graphics_pipeline *previous, const struct radv_graphics_pipeline *next,
                 VkShaderStageFlags kept)
{
   const VkShaderStageFlags now = next->active_stages & RADV_GRAPHICS_STAGE_BITS;
   return now && kept == now && (previous->active_stages & RADV_GRAPHICS_STAGE_BITS) == now;
}

'''


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Unexpected pipeline switch context (%d): %s' % (text.count(old), old[:120]))
    return text.replace(old, new, 1)


def patch_header(text):
    if MARK in text:
        return text
    return replace(text, '   struct radv_graphics_pipeline *emitted_graphics_pipeline;\n',
                   '   struct radv_graphics_pipeline *emitted_graphics_pipeline;\n'
                   '   bool pw_pipe_rebind; /* ' + MARK + ': secondary command buffers ran since the last switch */\n')


def patch_commands(text):
    if MARK in text:
        return text
    if '#include "pw_perf_experiments.h"' not in text:
        raise ValueError('Run patch-mesa-perf-experiments.py first')

    # Registers
    text = replace(text, 'static void\nradv_emit_graphics_shaders(struct radv_cmd_buffer *cmd_buffer)\n{\n',
                   HELPER + 'static void\nradv_emit_graphics_shaders(struct radv_cmd_buffer *cmd_buffer, '
                   'VkShaderStageFlags kept)\n{\n')
    text = replace(text, '''   radv_foreach_stage (s, cmd_buffer->state.active_stages & RADV_GRAPHICS_STAGE_BITS) {
      switch (s) {
      case MESA_SHADER_VERTEX:
         radv_emit_vertex_shader(cmd_buffer);''', '''   radv_foreach_stage (s, cmd_buffer->state.active_stages & RADV_GRAPHICS_STAGE_BITS) {
      if (s != MESA_SHADER_FRAGMENT && (kept & mesa_to_vk_shader_stage(s)))
         continue;
      switch (s) {
      case MESA_SHADER_VERTEX:
         radv_emit_vertex_shader(cmd_buffer);''')
    text = replace(text, '''         radv_emit_fragment_shader(cmd_buffer);
         radv_emit_ps_inputs(cmd_buffer);
''', '''         if (!(kept & VK_SHADER_STAGE_FRAGMENT_BIT))
            radv_emit_fragment_shader(cmd_buffer);
         /* the inputs also depend on the last stage before it; callers skip everything when all stay */
         radv_emit_ps_inputs(cmd_buffer);
''')
    text = replace(text, '''   if (cmd_buffer->state.emitted_graphics_pipeline == pipeline)
      return;

   radv_emit_graphics_shaders(cmd_buffer);
''', '''   const struct radv_graphics_pipeline *emitted = cmd_buffer->state.emitted_graphics_pipeline;
   if (emitted == pipeline)
      return;

   /* emitted is NULL wherever the registers may not be a pipeline's: a new command buffer, shader objects */
   const VkShaderStageFlags kept =
      emitted && pw_exp_enabled(PW_EXP_PIPE_SWITCH) ? pw_pipe_kept_stages(emitted, pipeline) : 0;
   if (!kept || !pw_pipe_all_kept(emitted, pipeline, kept))
      radv_emit_graphics_shaders(cmd_buffer, kept);
''')
    text = replace(text, '      radv_emit_graphics_shaders(cmd_buffer);\n      cmd_buffer->state.dirty &= '
                   '~RADV_CMD_DIRTY_GRAPHICS_SHADERS;',
                   '      radv_emit_graphics_shaders(cmd_buffer, 0);\n      cmd_buffer->state.dirty &= '
                   '~RADV_CMD_DIRTY_GRAPHICS_SHADERS;')

    # Binding. Returns true when the descriptor sets' user SGPRs stay right too.
    text = replace(text, 'static ALWAYS_INLINE void\nradv_bind_graphics_pipeline(',
                   'static ALWAYS_INLINE bool\nradv_bind_graphics_pipeline(')
    text = replace(text, '''   if (cmd_buffer->state.graphics_pipeline == graphics_pipeline)
      return;

   radv_foreach_stage (
      stage, (cmd_buffer->state.active_stages | graphics_pipeline->active_stages) & RADV_GRAPHICS_STAGE_BITS) {
      radv_bind_shader(''', '''   if (cmd_buffer->state.graphics_pipeline == graphics_pipeline)
      return false;

   const struct radv_graphics_pipeline *previous = cmd_buffer->state.graphics_pipeline;
   VkShaderStageFlags kept = previous ? pw_pipe_kept_stages(previous, graphics_pipeline) : 0;
   bool all_kept = kept && pw_pipe_all_kept(previous, graphics_pipeline, kept);
   pw_exp_event(PW_EXP_PIPE, all_kept, 0);
   if (kept && !all_kept)
      pw_exp_event(PW_EXP_PIPE_PART, !!(kept & VK_SHADER_STAGE_FRAGMENT_BIT), 0);

   if (!pw_exp_enabled(PW_EXP_PIPE_SWITCH) || cmd_buffer->state.pw_pipe_rebind)
      kept = 0;
   radv_foreach_stage (s, kept) {
      if (cmd_buffer->state.shaders[s] != graphics_pipeline->base.shaders[s])
         kept = 0;
   }
   all_kept &= kept != 0;
   cmd_buffer->state.pw_pipe_rebind = false;
   const bool same_layout = kept && previous->base.push_constant_size == graphics_pipeline->base.push_constant_size &&
      previous->base.need_push_constants_upload == graphics_pipeline->base.need_push_constants_upload &&
      previous->base.dynamic_offset_count == graphics_pipeline->base.dynamic_offset_count &&
      previous->base.need_indirect_descriptors == graphics_pipeline->base.need_indirect_descriptors;

   /* The vertex buffer descriptors hold the strides, and a pipeline changes static strides without marking the
    * descriptors dirty: binding the vertex shader did. */
   if ((kept & VK_SHADER_STAGE_VERTEX_BIT) &&
       (cmd_buffer->state.dirty_dynamic & (RADV_DYNAMIC_VERTEX_INPUT_BINDING_STRIDE | RADV_DYNAMIC_VERTEX_INPUT)))
      cmd_buffer->state.dirty |= RADV_CMD_DIRTY_VERTEX_BUFFER;

   /* PS_STATE holds the sample shading rate, which the same fragment shader can have different in another pipeline;
    * nothing but binding that shader marked it dirty. */
   if ((kept & VK_SHADER_STAGE_FRAGMENT_BIT) &&
       radv_get_user_sgpr_info(graphics_pipeline->base.shaders[MESA_SHADER_FRAGMENT], AC_UD_PS_STATE)->sgpr_idx != -1)
      cmd_buffer->state.dirty |= RADV_CMD_DIRTY_PS_STATE;

   radv_foreach_stage (
      stage, (cmd_buffer->state.active_stages | graphics_pipeline->active_stages) & RADV_GRAPHICS_STAGE_BITS) {
      if (kept & mesa_to_vk_shader_stage(stage))
         continue;
      radv_bind_shader(''')
    text = replace(text, '   cmd_buffer->push_constant_stages |= graphics_pipeline->active_stages;\n\n'
                   '   /* Prefetch all pipeline shaders at first draw time. */\n'
                   '   cmd_buffer->state.prefetch_L2_mask |= RADV_PREFETCH_GFX_SHADERS;\n',
                   '   cmd_buffer->push_constant_stages |= graphics_pipeline->active_stages & ~(same_layout ? kept : 0);\n\n'
                   '   /* Prefetch all pipeline shaders at first draw time, unless it brings no new one. */\n'
                   '   if (!all_kept)\n'
                   '      cmd_buffer->state.prefetch_L2_mask |= RADV_PREFETCH_GFX_SHADERS;\n')
    text = replace(text, '''         cmd_buffer->state.dirty |= RADV_CMD_DIRTY_FSR_SURFACE_STATE;
   }
}

VKAPI_ATTR void VKAPI_CALL
radv_CmdBindPipeline(''', '''         cmd_buffer->state.dirty |= RADV_CMD_DIRTY_FSR_SURFACE_STATE;
   }

   return all_kept && same_layout;
}

VKAPI_ATTR void VKAPI_CALL
radv_CmdBindPipeline(''')
    text = replace(text, '   radv_reset_shader_object_state(cmd_buffer, pipelineBindPoint);\n\n'
                   '   switch (pipelineBindPoint) {\n   case VK_PIPELINE_BIND_POINT_COMPUTE: {\n'
                   '      struct radv_compute_pipeline *compute_pipeline = radv_pipeline_to_compute(pipeline);',
                   '   bool pw_descriptors_kept = false; /* sets bound since are already dirty */\n\n'
                   '   radv_reset_shader_object_state(cmd_buffer, pipelineBindPoint);\n\n'
                   '   switch (pipelineBindPoint) {\n   case VK_PIPELINE_BIND_POINT_COMPUTE: {\n'
                   '      struct radv_compute_pipeline *compute_pipeline = radv_pipeline_to_compute(pipeline);')
    text = replace(text, '      radv_bind_graphics_pipeline(cmd_buffer, graphics_pipeline);\n',
                   '      pw_descriptors_kept = radv_bind_graphics_pipeline(cmd_buffer, graphics_pipeline);\n')
    text = replace(text, '      pipeline->need_indirect_descriptors;\n\n'
                   '   radv_mark_descriptors_dirty(cmd_buffer, pipelineBindPoint);\n',
                   '      pipeline->need_indirect_descriptors;\n\n   if (!pw_descriptors_kept)\n'
                   '      radv_mark_descriptors_dirty(cmd_buffer, pipelineBindPoint);\n')

    # Secondary command buffers
    text = replace(text, '   radv_mark_descriptors_dirty(primary, VK_PIPELINE_BIND_POINT_GRAPHICS);\n',
                   '   primary->state.pw_pipe_rebind = true;\n'
                   '   radv_mark_descriptors_dirty(primary, VK_PIPELINE_BIND_POINT_GRAPHICS);\n')
    return text


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    vulkan = Path(sys.argv[1]) / 'src/amd/vulkan'
    files = ((vulkan / 'radv_cmd_buffer.h', patch_header), (vulkan / 'radv_cmd_buffer.c', patch_commands))
    output = [(path, patch(path.read_text())) for path, patch in files]  # all contexts checked before any write
    for path, text in output:
        path.write_text(text)
    print('patch-mesa-pipeline-switch: applied (off by default)')


if __name__ == '__main__':
    main()
