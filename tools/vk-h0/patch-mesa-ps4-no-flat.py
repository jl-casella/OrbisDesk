#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""ACO: no FLAT memory instructions on the PS4 (GFX7); MUBUF with a 64-bit address instead.

A shader that reads or writes memory through a 64-bit address that differs per
invocation (VK_KHR_buffer_device_address; vkd3d-proton uses it) is compiled to
flat_load/flat_store/flat_atomic on GFX7. FLAT decides by the kernel's aperture
registers whether an address is global, shared or scratch memory. The desktop's
compositor stopped the GPU with such a shader (docs/HARDWARE_W152.md) and has
avoided FLAT since (docs/HARDWARE_W153.md); games' shaders still got it.

GFX7's buffer instructions can take the whole 64-bit address in VGPRs (the
addr64 bit). ACO already does this on GFX6, which has no FLAT, and its
assembler accepts the bit on GFX7. So GFX7 now takes the GFX6 path:

- lower_global_address(): FLAT from GFX8 on. A VGPR address with a VGPR offset
  is added up into one address, as on GFX6 (GFX7 only had SGPR addresses here).
- The three assertions that a VGPR address means GFX6 accept GFX7.

ps4-linux-baikal (github.com/rtyker/ps4-linux-baikal) reports the same hang on
Linux and the same way out; this patch was written for Mesa 26.0.8.
Only the PS4's Mesa is patched, so there is no platform check. The build id is
a hash of the patched sources: no shader with FLAT is loaded from the disk cache.
Idempotent; usage: patch-mesa-ps4-no-flat.py MESA_SRC
"""
import pathlib
import sys

MARK = 'OrbisDesk PS4 no FLAT v1'
FILE = 'src/amd/compiler/instruction_selection/aco_select_nir_intrinsics.cpp'
EDITS = [
    ('''   else if (bld.program->gfx_level >= GFX7 && address.type() == RegType::vgpr)
      format = Format::FLAT;
''', '''   else if (bld.program->gfx_level >= GFX8 && address.type() == RegType::vgpr)
      format = Format::FLAT; /* ''' + MARK + ''': GFX7 uses MUBUF-addr64 */
'''),
    ('''         if (offset.type() == RegType::vgpr && bld.program->gfx_level > GFX6) {
            assert(address.type() == RegType::sgpr);
''', '''         if (offset.type() == RegType::vgpr && bld.program->gfx_level > GFX6 &&
             address.type() == RegType::sgpr) {
'''),
    ('''      assert(bld.program->gfx_level == GFX6 || addr.type() != RegType::vgpr);
''', '''      assert(bld.program->gfx_level <= GFX7 || addr.type() != RegType::vgpr);
'''),
    ('''         assert(ctx->options->gfx_level == GFX6 || write_address.type() != RegType::vgpr);
''', '''         assert(ctx->options->gfx_level <= GFX7 || write_address.type() != RegType::vgpr);
'''),
    ('''      assert(ctx->options->gfx_level == GFX6 || addr.type() != RegType::vgpr);
''', '''      assert(ctx->options->gfx_level <= GFX7 || addr.type() != RegType::vgpr);
'''),
]


def patch(text):
    if MARK in text:
        return text
    for old, new in EDITS:
        if text.count(old) != 1:
            raise SystemExit('Unexpected context in aco_select_nir_intrinsics.cpp (PS4 no FLAT): ' +
                             old.strip().splitlines()[0])
        text = text.replace(old, new)
    return text


if __name__ == '__main__':
    path = pathlib.Path(sys.argv[1]) / FILE
    path.write_text(patch(path.read_text()))
    print('patch-mesa-ps4-no-flat: applied')
