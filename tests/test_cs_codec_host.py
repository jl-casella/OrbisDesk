#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Byte-exact differential test against the actual original shared codec."""
import argparse,subprocess,tempfile,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools'))
from wine_vk_cs_experiments import patch_codec
p=argparse.ArgumentParser();p.add_argument('--codec-dir',type=Path,required=True);a=p.parse_args()
TEST=r'''
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include "pw_vk_codec.h"
extern void pw_vk_codec_fixed_set(int);
extern int reference_value(struct pw_vk_codec *,void *,size_t,unsigned);
int main(void){
 for(unsigned mode=0;mode<2;mode++)for(unsigned decode=0;decode<2;decode++)for(unsigned wide=0;wide<2;wide++)
 for(size_t n=0;n<=10;n++)for(size_t capacity=0;capacity<=24;capacity++)for(size_t offset=0;offset<4;offset++){
  unsigned char a[32],b[32],av[16],bv[16];memset(a,0xa5,sizeof(a));memcpy(b,a,sizeof(a));memset(av,0,sizeof(av));av[0]=123;memcpy(bv,av,sizeof(av));
  struct pw_vk_codec ca={.wire=a,.capacity=capacity,.used=offset,.decode=decode},cb=ca;cb.wire=b;
  pw_vk_codec_fixed_set(mode);int x=reference_value(&ca,av,n,wide),y=pw_vk_codec_value(&cb,bv,n,wide);
  assert(x==y&&ca.used==cb.used&&!memcmp(a,b,sizeof(a))&&!memcmp(av,bv,sizeof(av)));
 }
 /* Overlapping encode inputs stay rejected, including the fixed-copy mode. */
 unsigned char wire[32]={0};struct pw_vk_codec c={.wire=wire,.capacity=32};
 assert(!pw_vk_codec_value(&c,wire+1,4,0)&&!c.used);
 puts("PASS: actual original vs specialized codec, both flags, encode/decode, all scalar widths/widening, capacities, offsets, rejection and exact bytes");
}
'''
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory);original=(a.codec_dir/'pw_vk_codec.c').read_text();(work/'optimized.c').write_text(patch_codec(original))
    names=('source','value','bytes','array','string','template')
    prefix='\n'.join('#define pw_vk_codec_'+n+' reference_'+n for n in names)+'\n'
    (work/'reference.c').write_text(prefix+original);(work/'test.c').write_text(TEST)
    subprocess.run(['cc','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(a.codec_dir),str(work/'reference.c'),str(work/'optimized.c'),str(work/'test.c'),'-o',str(work/'check')],check=True)
    subprocess.run([str(work/'check')],check=True)
