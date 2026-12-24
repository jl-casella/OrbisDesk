#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
import subprocess,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CODE=r'''
#define _GNU_SOURCE
#include <assert.h>
#include "native/hw_perf_experiments.h"
#include "native/hw_cs_experiments.h"
int main(void){
 struct hw_cs_config c=hw_cs_load();assert(c.flags==7&&!c.trace&&!strcmp(getenv("PW_CS_TRACE"),"0"));
 assert(!strcmp(getenv("PW_CS_CODEC_FIXED"),"1")&&!strcmp(getenv("PW_CS_FORMAT_CACHE"),"1")&&!strcmp(getenv("PW_CS_WEAK_FLUSH"),"1"));
 for(unsigned mask=0;mask<8;mask++)for(unsigned trace=0;trace<2;trace++){
  char text[256];int n=snprintf(text,sizeof(text),"version=1\ncodec_fixed=%u\nformat_cache=%u\nweak_flush=%u\ntrace=%u\n",!!(mask&1),!!(mask&2),!!(mask&4),trace);
  assert(hw_cs_parse(text,n,&c)&&c.flags==mask&&c.trace==trace);
  FILE *f=fopen(HW_CS_FILE,"w");assert(f);assert(fwrite(text,1,n,f)==(size_t)n&&!fclose(f));c=hw_cs_load();assert(c.flags==mask&&c.trace==trace);
  assert(!hw_cs_parse(text,n+1,&c));
 }
 const char *bad[]={"version=1\n", "version=1\ncodec_fixed=1\nformat_cache=1\nweak_flush=1\ntrace=1\ntrace=0\n", "version=1\ncodec_fixed=1\nformat_cache=1\nweak_flush=2\ntrace=1\n"};
 for(unsigned i=0;i<3;i++){FILE *f=fopen(HW_CS_FILE,"w");assert(f);assert(fputs(bad[i],f)>=0&&!fclose(f));c=hw_cs_load();assert(!c.flags&&!c.trace);}
 puts("PASS: CS optimization defaults on, diagnostics off, all flags and trace combinations, NUL/duplicate/dependency rejection and real file export");
}
'''
with tempfile.TemporaryDirectory() as directory:
    p=Path(directory);(p/'test.c').write_text(CODE)
    subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-misleading-indentation','-fsanitize=address,undefined','-DHW_CS_FILE="'+str(p/'config')+'"','-I'+str(ROOT),str(p/'test.c'),'-o',str(p/'test')],check=True)
    subprocess.run([str(p/'test')],check=True)
