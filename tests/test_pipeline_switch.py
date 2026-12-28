#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The patched RADV pipeline bind and emit functions, run on the host against stubs of what they call."""
from pathlib import Path
import argparse
import importlib.util
import subprocess
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def function(text, name):
    """The definition of <name>, from its return type."""
    at = text.index('\n' + name + '(')
    begin = text.rfind('\n', 0, at) + 1
    return text[begin:text.index('\n}\n', at) + 3]


PRE = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "pw_perf_experiments.h"
#define ALWAYS_INLINE inline
#define UNREACHABLE(s) assert(!s)
#define VKAPI_ATTR
#define VKAPI_CALL
#define VK_FROM_HANDLE(type, name, value) struct type *name = (struct type *)value
typedef uint32_t VkShaderStageFlags;
enum {MESA_SHADER_VERTEX, MESA_SHADER_TESS_CTRL, MESA_SHADER_TESS_EVAL, MESA_SHADER_GEOMETRY, MESA_SHADER_FRAGMENT,
      MESA_SHADER_COMPUTE, MESA_SHADER_TASK, MESA_SHADER_MESH, STAGES};
enum {VK_SHADER_STAGE_VERTEX_BIT = 1, VK_SHADER_STAGE_GEOMETRY_BIT = 8, VK_SHADER_STAGE_FRAGMENT_BIT = 16,
      TESS_BITS = 6, RADV_GRAPHICS_STAGE_BITS = 0xdf};
enum {GFX7, GFX10_3, GFX11, GFX12};
enum {RADV_CMD_DIRTY_PIPELINE = 1, RADV_CMD_DIRTY_VERTEX_BUFFER = 2, RADV_CMD_DIRTY_FRAMEBUFFER = 4,
      RADV_CMD_DIRTY_RAST_SAMPLES_STATE = 8, RADV_CMD_DIRTY_FSR_SURFACE_STATE = 16,
      RADV_CMD_DIRTY_PS_STATE = 32};
enum {RADV_DYNAMIC_VERTEX_INPUT_BINDING_STRIDE = 1, RADV_DYNAMIC_VERTEX_INPUT = 2, RADV_PREFETCH_GFX_SHADERS = 7};
enum {AC_UD_PS_STATE};
typedef enum {VK_PIPELINE_BIND_POINT_GRAPHICS, VK_PIPELINE_BIND_POINT_COMPUTE, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR} VkPipelineBindPoint;
#define mesa_to_vk_shader_stage(s) (1u << (s))
#define radv_foreach_stage(s, bits) for (uint32_t s, left_ = (bits); left_ && ((s = __builtin_ctz(left_)), 1); left_ &= left_ - 1)
struct radv_userdata_info {int sgpr_idx;};
struct radv_shader {struct {bool merged_shader_compiled_separately; struct {bool has_prolog;} vs; struct {bool has_epilog;} ps;} info;
   struct {uint32_t spi_vs_out_config; struct {uint32_t spi_gs_out_config_ps;} ps;} regs; struct radv_userdata_info ps_state;};
struct radv_pipeline {struct radv_shader *shaders[STAGES], *gs_copy_shader; uint32_t push_constant_size, dynamic_offset_count;
   bool need_push_constants_upload, need_indirect_descriptors;};
struct ms {int x;};
struct radv_graphics_pipeline {struct radv_pipeline base; uint32_t active_stages, dynamic_state; void *sqtt_shaders_reloc; int custom_blend_mode;
   struct ms ms; uint32_t db_render_control, ia_multi_vgt_param; bool uses_out_of_order_rast, uses_vrs_attachment, uses_vrs, uses_vrs_coarse_shading;};
struct radv_compute_pipeline {struct radv_pipeline base;}; struct radv_ray_tracing_pipeline {struct radv_pipeline base;};
struct radv_physical_device {struct {int gfx_level;} info;}; struct radv_device {int x;};
struct radv_vgt_shader_key {int x;}; struct radv_cmd_stream {int x;};
struct radv_cmd_buffer {struct {struct radv_graphics_pipeline *graphics_pipeline, *emitted_graphics_pipeline; bool pw_pipe_rebind;
      struct radv_shader *shaders[STAGES], *gs_copy_shader, *last_vgt_shader; uint32_t active_stages, dirty, dirty_dynamic, prefetch_L2_mask,
      db_render_control, ia_multi_vgt_param; bool uses_out_of_order_rast, uses_vrs_attachment, uses_vrs, uses_vrs_coarse_shading;} state;
   struct {uint32_t size; bool need_upload;} push_constant_state[3]; struct {uint32_t dynamic_offset_count; bool need_indirect_descriptors;} descriptors[3];
   uint32_t push_constant_stages; struct radv_cmd_stream *cs; struct {struct radv_cmd_stream *cs;} gang;};
typedef struct radv_cmd_buffer *VkCommandBuffer; typedef struct radv_pipeline *VkPipeline;
static unsigned flags, bound, emitted, inputs, vgt, sets_dirty, events[PW_EXP_METRICS], work[PW_EXP_METRICS];
int pw_exp_enabled(unsigned f) {return !!(flags & f);}
void pw_exp_event(unsigned k, uint64_t w, uint64_t ns) {(void)ns; events[k]++; work[k] += w;}
static struct radv_physical_device gfx7 = {{GFX7}}; static struct radv_device the_device;
#define radv_cmd_buffer_device(c) (&the_device)
#define radv_device_physical(d) (&gfx7)
#define radv_get_user_sgpr_info(s, i) (&(s)->ps_state)
#define radv_get_shader(s, i) ((s)[i])
#define radv_device_fault_detection_enabled(d) false
#define vk_to_bind_point(b) (b)
#define radv_pipeline_to_graphics(p) ((struct radv_graphics_pipeline *)(p))
#define radv_pipeline_to_compute(p) ((struct radv_compute_pipeline *)(p))
#define radv_pipeline_to_ray_tracing(p) ((struct radv_ray_tracing_pipeline *)(p))
#define radv_bind_compute_pipeline(c, p) (void)(p)
#define radv_bind_rt_pipeline(c, p) (void)(p)
#define radv_reset_shader_object_state(c, b) (void)0
#define radv_bind_fragment_output_state(...) (void)ps
#define radv_bind_multisample_state(...) (void)0
#define radv_bind_custom_blend_mode(...) (void)0
#define radv_sqtt_emit_relocated_shaders(...) (void)0
#define radv_cs_add_buffer(...) (void)cs
#define radv_save_pipeline(...) (void)0
#define radv_emit_fragment_shader_state(...) (void)0
#define radv_emit_compute_shader(...) (void)0
#define radeon_begin(...) (void)0
#define radeon_end() (void)0
#define gfx12_push_sh_reg(r, v) (void)(v)
#define radv_get_vgt_shader_key(...) ((struct radv_vgt_shader_key){0})
#define radv_emit_vgt_gs_mode(c) vgt++
#define radv_emit_vgt_reuse(c, k) (void)(k)
#define radv_emit_vgt_shader_config(c, k) (void)(k)
#define gfx103_emit_vgt_draw_payload_cntl(c) (void)0
#define gfx103_emit_vrs_state(c) (void)0
#define radv_emit_vertex_shader(c) (emitted |= 1)
#define radv_emit_tess_ctrl_shader(c) (emitted |= 2)
#define radv_emit_tess_eval_shader(c) (emitted |= 4)
#define radv_emit_geometry_shader(c) (emitted |= 8)
#define radv_emit_fragment_shader(c) (emitted |= 16)
#define radv_emit_mesh_shader(c) (emitted |= 128)
#define radv_emit_ps_inputs(c) inputs++
#define radv_mark_descriptors_dirty(c, b) sets_dirty++
static void radv_bind_dynamic_state(struct radv_cmd_buffer *c, const uint32_t *d) {c->state.dirty_dynamic |= *d;}
static void radv_bind_gs_copy_shader(struct radv_cmd_buffer *c, struct radv_shader *s) {c->state.gs_copy_shader = s;}
static void radv_bind_shader(struct radv_cmd_buffer *c, struct radv_shader *s, unsigned stage)
{
   bound |= 1u << stage; c->state.shaders[stage] = s;
   if (stage == MESA_SHADER_FRAGMENT && s && s->ps_state.sgpr_idx != -1) c->state.dirty |= RADV_CMD_DIRTY_PS_STATE; /* as RADV's */
   if (s) c->state.active_stages |= 1u << stage; else c->state.active_stages &= ~(1u << stage);
}
'''

MAIN = r'''
static struct radv_shader vs, vs2, gs, gs2, tcs, tes, fs, fs2, copy, copy2;
static struct radv_graphics_pipeline pipeline(struct radv_shader *v, struct radv_shader *g, struct radv_shader *f)
{
   struct radv_graphics_pipeline p = {0};
   p.base.shaders[MESA_SHADER_VERTEX] = v; p.base.shaders[MESA_SHADER_GEOMETRY] = g; p.base.shaders[MESA_SHADER_FRAGMENT] = f;
   p.base.gs_copy_shader = g ? &copy : NULL; p.active_stages = 1 | (g ? 8 : 0) | (f ? 16 : 0);
   return p;
}
static struct radv_cmd_buffer c;
static void reset(void) {bound = emitted = inputs = vgt = sets_dirty = 0; memset(events, 0, sizeof(events)); memset(work, 0, sizeof(work));
   c.push_constant_stages = c.state.dirty = c.state.dirty_dynamic = c.state.prefetch_L2_mask = 0;}
static void start(struct radv_graphics_pipeline *a)
{
   memset(&c, 0, sizeof(c)); radv_CmdBindPipeline(&c, VK_PIPELINE_BIND_POINT_GRAPHICS, &a->base); radv_emit_graphics_pipeline(&c); reset();
}
static void go(struct radv_graphics_pipeline *b)
{
   const bool switches = c.state.graphics_pipeline != b;
   radv_CmdBindPipeline(&c, VK_PIPELINE_BIND_POINT_GRAPHICS, &b->base); radv_emit_graphics_pipeline(&c);
   for (unsigned s = 0; s < STAGES; s++) assert(c.state.shaders[s] == b->base.shaders[s]);
   assert(c.state.active_stages == b->active_stages && c.state.graphics_pipeline == b && c.state.emitted_graphics_pipeline == b);
   assert((!switches || (c.state.dirty & RADV_CMD_DIRTY_PIPELINE)) && c.state.gs_copy_shader == b->base.gs_copy_shader);
}
/* everything as before the patch */
static void full(struct radv_graphics_pipeline *a, struct radv_graphics_pipeline *b)
{
   assert(bound == (a->active_stages | b->active_stages) && emitted == b->active_stages && vgt == 1 && sets_dirty == 1);
   assert(inputs == !!(b->active_stages & 16) && c.push_constant_stages == b->active_stages && c.state.prefetch_L2_mask == 7);
}
int main(void)
{
   fs.ps_state.sgpr_idx = fs2.ps_state.sgpr_idx = -1;
   struct radv_graphics_pipeline a = pipeline(&vs, NULL, &fs), same = a, ps = pipeline(&vs, NULL, &fs2), pre = pipeline(&vs2, NULL, &fs),
      depth = pipeline(&vs, NULL, NULL), geo = pipeline(&vs, &gs, &fs), geo_ps = pipeline(&vs, &gs, &fs2), geo2 = pipeline(&vs, &gs2, &fs);
   struct radv_graphics_pipeline *all[] = {&a, &same, &ps, &pre, &depth, &geo, &geo_ps, &geo2};
   for (unsigned i = 0; i < 8; i++) for (unsigned j = 0; j < 8; j++) if (i != j) {
      flags = 31; start(all[i]); go(all[j]); full(all[i], all[j]);          /* off: the original path */
      flags = 63; start(all[i]); go(all[j]);                               /* on: every new stage is bound and emitted */
      for (unsigned s = 0; s < STAGES; s++) if (all[i]->base.shaders[s] != all[j]->base.shaders[s]) {
         assert(bound & (1u << s));
         if (all[j]->base.shaders[s]) assert((emitted & (1u << s)) && (c.push_constant_stages & (1u << s)) && vgt == 1 && sets_dirty == 1);
      }
   }
   start(&a); go(&same); assert(!bound && !emitted && !inputs && !vgt && !sets_dirty && !c.push_constant_stages && !c.state.prefetch_L2_mask);
   assert(events[PW_EXP_PIPE] == 1 && work[PW_EXP_PIPE] == 1 && !events[PW_EXP_PIPE_PART]);
   start(&a); go(&a); assert(!events[PW_EXP_PIPE] && sets_dirty == 1);       /* the same pipeline: unchanged */
   start(&a); go(&ps); assert(bound == 16 && emitted == 16 && inputs == 1 && c.push_constant_stages == 16 && events[PW_EXP_PIPE_PART] == 1 && !work[PW_EXP_PIPE_PART]);
   start(&a); go(&pre); assert(bound == 1 && emitted == 1 && inputs == 1 && c.push_constant_stages == 1 && work[PW_EXP_PIPE_PART] == 1);
   start(&geo); go(&geo_ps); assert(bound == 16 && emitted == 16);
   start(&geo); go(&geo2); assert(bound == 9 && emitted == 9 && inputs == 1);
   start(&geo); struct radv_graphics_pipeline other_copy = geo; other_copy.base.gs_copy_shader = &copy2; go(&other_copy); assert(bound == 9 && emitted == 9);
   fs.ps_state.sgpr_idx = 3; start(&a); go(&pre); full(&a, &pre); start(&a); go(&same); assert(!bound);
   /* PS_STATE also holds pipeline state (sample shading): sent on every switch, whatever stays bound */
   for (unsigned on = 0; on < 2; on++) for (unsigned i = 0; i < 8; i++) for (unsigned j = 0; j < 8; j++) if (i != j) {
      flags = on ? 63 : 31; start(all[i]); go(all[j]);
      assert(!!(c.state.dirty & RADV_CMD_DIRTY_PS_STATE) == (all[j]->base.shaders[MESA_SHADER_FRAGMENT] == &fs));
   }
   fs.ps_state.sgpr_idx = -1; start(&a); go(&same); assert(!(c.state.dirty & RADV_CMD_DIRTY_PS_STATE));
   /* emit alone after the pipelines moved on without a draw */
   start(&a); radv_CmdBindPipeline(&c, VK_PIPELINE_BIND_POINT_GRAPHICS, &pre.base); go(&same); assert(!emitted && !vgt && bound == 1);
   /* static strides */
   struct radv_graphics_pipeline stride = a; stride.dynamic_state = RADV_DYNAMIC_VERTEX_INPUT_BINDING_STRIDE;
   start(&a); go(&stride); assert(!bound && (c.state.dirty & RADV_CMD_DIRTY_VERTEX_BUFFER)); start(&a); go(&same); assert(!(c.state.dirty & RADV_CMD_DIRTY_VERTEX_BUFFER));
   /* other layouts */
   struct radv_graphics_pipeline layouts[4] = {a, a, a, a}; layouts[0].base.push_constant_size = 16; layouts[1].base.dynamic_offset_count = 1;
   layouts[2].base.need_push_constants_upload = true; layouts[3].base.need_indirect_descriptors = true;
   for (unsigned i = 0; i < 4; i++) {start(&a); go(&layouts[i]); assert(!bound && c.push_constant_stages == 17 && sets_dirty == 1);}
   /* secondary command buffers, and only the switch after them */
   start(&a); c.state.pw_pipe_rebind = true; radv_CmdBindPipeline(&c, VK_PIPELINE_BIND_POINT_GRAPHICS, &same.base);
   assert(bound == 17 && sets_dirty == 1 && c.push_constant_stages == 17); reset(); go(&a); assert(!bound && !sets_dirty);
   /* state shaders that are not the previous pipeline's, a new command buffer */
   start(&a); c.state.shaders[0] = &vs2; radv_CmdBindPipeline(&c, VK_PIPELINE_BIND_POINT_GRAPHICS, &same.base); assert(bound == 17);
   memset(&c, 0, sizeof(c)); reset(); go(&a); full(&a, &a);
   /* never kept: tessellation, prologs, epilogs, separately compiled stages */
   struct radv_graphics_pipeline tess = a, tess2; tess.base.shaders[1] = &tcs; tess.base.shaders[2] = &tes; tess.active_stages |= TESS_BITS; tess2 = tess;
   start(&tess); go(&tess2); assert((bound & 7) == 7 && (emitted & 7) == 7);
   vs.info.vs.has_prolog = true; start(&a); go(&same); assert((bound & 1) && (emitted & 1)); vs.info.vs.has_prolog = false;
   vs.info.merged_shader_compiled_separately = true; start(&a); go(&same); assert((bound & 1) && (emitted & 1)); vs.info.merged_shader_compiled_separately = false;
   fs.info.ps.has_epilog = true; start(&a); go(&same); assert(bound == 16 && emitted == 16); fs.info.ps.has_epilog = false;
   puts("PASS: actual bind and emit functions: off unchanged, on keeps only unchanged shaders, layouts, strides, secondaries");
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, required=True)
    args = parser.parse_args()
    experiments = module('perf_patch', ROOT / 'tools/vk-h0/patch-mesa-perf-experiments.py')
    patch = module('pipe_patch', ROOT / 'tools/vk-h0/patch-mesa-pipeline-switch.py')
    with tarfile.open(args.archive) as archive:
        header, commands = (archive.extractfile('mesa-26.0.8/src/amd/vulkan/radv_cmd_buffer.' + e).read().decode() for e in 'hc')
    try:
        patch.patch_commands(commands)
    except ValueError:
        pass
    else:
        raise AssertionError('patched a tree without the performance experiments')
    text = patch.patch_commands(experiments.patch_commands(commands))
    assert patch.patch_commands(text) == text and patch.patch_header(patch.patch_header(header)) == patch.patch_header(header)
    assert 'primary->state.pw_pipe_rebind = true;' in function(text, 'radv_CmdExecuteCommands')
    body = '\n#define PW_PIPE_PRE_RAST (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_GEOMETRY_BIT)\n' + '\n'.join(
        function(text, n) for n in ('pw_pipe_kept_stages', 'pw_pipe_all_kept', 'radv_emit_graphics_shaders',
                                    'radv_emit_graphics_pipeline', 'radv_bind_graphics_pipeline', 'radv_CmdBindPipeline'))
    with tempfile.TemporaryDirectory() as tmp:
        source, binary = Path(tmp) / 'switch.c', Path(tmp) / 'switch'
        source.write_text(PRE + body + MAIN)
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Wno-unused-function', '-Wno-unused-variable', '-Wno-unused-value',
                        '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-unused-but-set-variable', '-fsanitize=address,undefined', '-g', '-I' + str(ROOT / 'platform/ps4'),
                        str(source), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    main()
