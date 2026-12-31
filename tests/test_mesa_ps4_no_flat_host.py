#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host check of tools/vk-h0/patch-mesa-ps4-no-flat.py.

Compiles Mesa 26.0.8's lower_global_address() before and after the patch with
minimal ACO types, and checks for every GFX level and address/offset kind which
instruction format it picks and that the address it returns is the same:

- GFX7 with a VGPR address: FLAT before, MUBUF (addr64) after, and never an
  address and an offset both in VGPRs, which MUBUF-addr64 cannot take.
- GFX7 with an SGPR address, and all other levels: unchanged.

Also checks that the patch is idempotent, stops on unknown source, and is part
of the Mesa build. With --mesa DIR it is also applied to that source's text.
"""
from pathlib import Path
import argparse
import importlib.util
import os
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / 'tools/vk-h0/patch-mesa-ps4-no-flat.py'

FUNCTION = '''Format
lower_global_address(isel_context* ctx, Builder& bld, uint32_t offset_in, Temp* address_inout,
                     uint32_t* const_offset_inout, Temp* offset_inout, nir_src* offset_src)
{
   Temp address = *address_inout;
   uint64_t const_offset = *const_offset_inout + offset_in;
   Temp offset = *offset_inout;

   Format format = Format::MUBUF;
   if (bld.program->gfx_level >= GFX9)
      format = Format::GLOBAL;
   else if (bld.program->gfx_level >= GFX7 && address.type() == RegType::vgpr)
      format = Format::FLAT;

   uint64_t max_const_offset_plus_one =
      1; /* GFX7/8/9: FLAT loads do not support constant offsets */
   if (format == Format::GLOBAL)
      max_const_offset_plus_one = bld.program->dev.scratch_global_offset_max + UINT64_C(1);
   else if (format == Format::MUBUF)
      max_const_offset_plus_one = bld.program->dev.buf_offset_max + 1;
   uint64_t excess_offset = const_offset - (const_offset % max_const_offset_plus_one);
   const_offset %= max_const_offset_plus_one;

   if (!offset.id()) {
      address = add64_const64(bld, address, excess_offset / UINT32_MAX * UINT32_MAX);
      if (excess_offset % UINT32_MAX)
         offset = bld.copy(bld.def(s1), Operand::c32(excess_offset % UINT32_MAX));
   } else {
      /* If we add to "offset", we would transform the indended
       * "address + u2u64(offset) + u2u64(const_offset)" into
       * "address + u2u64(offset + const_offset)", so add to the address.
       */
      address = add64_const64(bld, address, excess_offset);
   }

   if (format == Format::MUBUF) {
      /* GFX6 (MUBUF): (SGPR address, SGPR offset) or (SGPR address, VGPR offset) */
      /* GFX6 (MUBUF-addr64): (VGPR address, SGPR offset) */
      /* Disallow SGPR address with both a const_offset and offset in case of possible overflow. */
      if (offset.id() &&
          (address.type() == RegType::vgpr ? offset.type() != RegType::sgpr
                                           : add_might_overflow(ctx, offset_src, const_offset))) {
         if (offset.type() == RegType::vgpr && bld.program->gfx_level > GFX6) {
            assert(address.type() == RegType::sgpr);
            address = add64_const64(bld, address, const_offset);
            const_offset = 0;
         } else {
            address = add64_32(bld, address, Operand(offset));
            offset = Temp();
         }
      }
      offset = offset.id() ? offset : bld.copy(bld.def(s1), Operand::zero());
   } else if (format == Format::FLAT) {
      /* GFX7,8 (FLAT): VGPR address */
      if (offset.id()) {
         address = add64_32(bld, address, Operand(offset));
         offset = Temp();
      }
      address = as_vgpr(bld, address);
   } else {
      /* GFX9+ (GLOBAL): (VGPR address), or (SGPR address and VGPR offset) */
      if (address.type() == RegType::vgpr && offset.id()) {
         address = add64_32(bld, address, Operand(offset));
         offset = Temp();
      } else if (address.type() == RegType::sgpr && offset.id()) {
         offset = as_vgpr(bld, offset);
      }
      if (address.type() == RegType::sgpr && !offset.id())
         offset = bld.copy(bld.def(v1), bld.copy(bld.def(s1), Operand::zero()));
   }

   *address_inout = address;
   *const_offset_inout = const_offset;
   *offset_inout = offset;

   return format;
}
'''

# the assertions in the load, store and atomic paths, which the patch also edits
ASSERTIONS = '''
void load()
{
      assert(bld.program->gfx_level == GFX6 || addr.type() != RegType::vgpr);
}
void store()
{
         assert(ctx->options->gfx_level == GFX6 || write_address.type() != RegType::vgpr);
}
void atomic()
{
      assert(ctx->options->gfx_level == GFX6 || addr.type() != RegType::vgpr);
}
'''

# A Temp carries its value, so the address the caller would use can be added up.
HARNESS = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
enum { GFX6 = 6, GFX7, GFX8, GFX9, GFX10 };
enum class Format { MUBUF, FLAT, GLOBAL };
enum class RegType { sgpr, vgpr };
struct Def { RegType type; };
struct Temp {
   RegType kind = RegType::sgpr; uint64_t value = 0; bool valid = false;
   RegType type() const { return kind; }
   unsigned id() const { return valid; }
};
struct Operand {
   uint64_t value;
   RegType kind = RegType::sgpr;
   explicit Operand(uint64_t v) : value(v) {}
   explicit Operand(Temp t) : value(t.value), kind(t.kind) {}
   Operand(const Temp& t, int) : Operand(t) {}
   static Operand c32(uint32_t v) { return Operand(uint64_t(v)); }
   static Operand zero() { return c32(0); }
};
struct Program { int gfx_level; struct { uint32_t scratch_global_offset_max = 4095, buf_offset_max = 4095; } dev; };
struct Builder {
   Program* program;
   Def def(RegType t) { return {t}; }
   Temp copy(Def d, Operand o) { return {d.type, o.value, true}; }
   Temp copy(Def d, Temp t) { return {d.type, t.value, true}; }
};
struct isel_context {};
struct nir_src {};
static const RegType s1 = RegType::sgpr, v1 = RegType::vgpr;
static bool overflow;
static bool add_might_overflow(isel_context*, nir_src*, uint64_t c) { return c && overflow; }
static Temp add64_32(Builder&, Temp a, Operand o)
{
   return {a.kind == RegType::vgpr || o.kind == RegType::vgpr ? RegType::vgpr : RegType::sgpr, a.value + o.value, true};
}
static Temp add64_const64(Builder&, Temp a, uint64_t c) { a.value += c; return a; }
static Temp as_vgpr(Builder&, Temp a) { a.kind = RegType::vgpr; return a; }
@FUNCTION@
int main()
{
   const uint64_t base = 0x43f9f60000ull;
   for (int gfx = GFX6; gfx <= GFX10; ++gfx)
      for (int a = 0; a < 2; ++a)
         for (int o = 0; o < 3; ++o)
            for (int might = 0; might < 2; ++might)
               for (uint32_t c : {0u, 16u, 5000u}) {
                  Program program; program.gfx_level = gfx;
                  Builder bld{&program}; isel_context ctx; nir_src src;
                  overflow = might;
                  Temp address{a ? RegType::vgpr : RegType::sgpr, base, true};
                  Temp offset;
                  if (o) offset = {o == 2 ? RegType::vgpr : RegType::sgpr, 0xfffffff0u, true};
                  const uint64_t want = base + offset.value + c;
                  uint32_t constant = c;
                  Format f = lower_global_address(&ctx, bld, 0, &address, &constant, &offset, &src);
                  assert(address.value + offset.value + constant == want);
                  const bool va = address.type() == RegType::vgpr, vo = offset.id() && offset.type() == RegType::vgpr;
                  if (f == Format::MUBUF) assert(!(va && vo) && constant <= 4095);
                  if (f == Format::FLAT) assert(va && !offset.id() && !constant);
                  printf("%d %c %d %d %u %s\n", gfx, a ? 'v' : 's', o, might, c,
                         f == Format::MUBUF ? va ? "addr64" : "mubuf" : f == Format::FLAT ? "flat" : "global");
               }
}
'''


def run(function, tmp, name):
    cxx = shlex.split(os.environ.get('CXX', 'c++'))
    source, binary = Path(tmp) / (name + '.cpp'), Path(tmp) / name
    source.write_text(HARNESS.replace('@FUNCTION@', function))
    subprocess.run([*cxx, '-std=c++17', '-Wall', '-o', str(binary), str(source)], check=True)
    lines = subprocess.run([str(binary)], capture_output=True, text=True, check=True).stdout.splitlines()
    return {tuple(line.split()[:-1]): line.split()[-1] for line in lines}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--mesa', type=Path, help='a Mesa 26.0.8 source tree to check the patch against')
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('no_flat', SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    source = FUNCTION + ASSERTIONS
    patched = module.patch(source)
    assert module.patch(patched) == patched, 'not idempotent'
    assert 'gfx_level == GFX6' not in patched, 'an assertion still means GFX6 only'
    try:
        module.patch(source.replace('GFX7 && address', 'GFX8 && address'))
    except SystemExit:
        pass
    else:
        raise AssertionError('unknown source was accepted')
    if args.mesa:
        text = (args.mesa / module.FILE).read_text()
        assert module.MARK in module.patch(text)
        assert module.MARK in text or FUNCTION in text, 'the function in this test differs from Mesa\'s'
        print('applies to', args.mesa)
    with tempfile.TemporaryDirectory() as tmp:
        before = run(FUNCTION, tmp, 'before')
        after = run(patched[:patched.index('\nvoid load()')], tmp, 'after')
    changed = {key for key in before if before[key] != after[key]}
    gfx7_vgpr = {key for key in before if key[0] == '7' and key[1] == 'v'}
    assert changed == gfx7_vgpr, changed ^ gfx7_vgpr
    assert {before[key] for key in gfx7_vgpr} == {'flat'} and {after[key] for key in gfx7_vgpr} == {'addr64'}
    assert 'flat' in {after[key] for key in after if key[0] == '8'}, 'GFX8 must keep FLAT'
    print(f'{len(before)} cases: {len(changed)} change, GFX7 with a VGPR address, flat -> addr64')
    assert SCRIPT.name in (ROOT / 'tools/vk-h0/build-mesa.sh').read_text(), 'not run by build-mesa.sh'
    print('ok')


if __name__ == '__main__':
    main()
