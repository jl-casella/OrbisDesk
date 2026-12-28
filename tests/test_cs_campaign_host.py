#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the actual automatic boot controller, including interruption paths."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[1]
CODE=r'''
#define _GNU_SOURCE
#include <assert.h>
#define PB_STATE_ROOT "legacy"
#define PB_RESULT_ROOT "unused"
#define PB_CONFIG "unused-config"
#define PB_NEXT "next"
#define CB_ROOT "state"
#define CB_RESULTS "results"
#define CB_CONTROL "control/"
#include "native/hw_perf_benchmark.h"
#define XB_ROOT "other"
#include "native/hw_cs_benchmark.h"
static void request(const char *s){char b[100];int n=snprintf(b,sizeof(b),"session=%s\nrepeats=3\n",s);assert(pb_write(CB_ROOT "/request.txt",b,n));}
static void consume(void){char b[1024];assert(pb_read(PB_NEXT,b,sizeof(b))>0);assert(strstr(b,"csbench32.exe\n--session\n"));assert(!unlink(PB_NEXT));}
static void complete(const char *s,unsigned step){char p[320],b[256];snprintf(p,sizeof(p),CB_RESULTS "/%s-s%02u.complete",s,step);int n=snprintf(b,sizeof(b),"schema=1\nsession=%s\nstep=%u\nflags=%u\ncpu_flags=%u\ntrace=%u\nstatus=pass\n",s,step,cb_flags(step),cb_flags(step)&1?7:3,cb_trace(step));assert(pb_write(p,b,n));}
int main(void){
 assert(!mkdir("state",0700));assert(!mkdir("results",0700));assert(!mkdir("control",0700));assert(!mkdir("legacy",0700));assert(!mkdir("other",0700));
 char path[320],b[4097];for(unsigned i=0;i<6;i++){snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);assert(pb_write(path,"original",8));}
 assert(cb_campaign_boot()==0);request("full");
 for(unsigned step=0;step<144;step++){assert(cb_campaign_boot()==1);char owned[512];struct cb_state c;strcpy(c.session,"full");c.repeats=3;for(unsigned i=0;i<6;i++){snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);int n=cb_owned(&c,i,step,owned,sizeof(owned));assert(pb_read(path,b,sizeof(b))==n&&!memcmp(b,owned,n));}consume();complete("full",step);}
 assert(cb_campaign_boot()==0);for(unsigned i=0;i<6;i++){snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);assert(pb_read(path,b,sizeof(b))==8&&!strcmp(b,"original"));}
 request("crash");assert(cb_campaign_boot()==1);consume();assert(cb_campaign_boot()==-1);assert(cb_campaign_boot()==0);
 request("external");assert(cb_campaign_boot()==1);consume();complete("external",0);assert(pb_write(CB_CONTROL "parallel-experiments.txt","user",4));assert(cb_campaign_boot()==-1);assert(pb_read(CB_CONTROL "parallel-experiments.txt",b,sizeof(b))==4&&!strcmp(b,"user"));
 request("pending");assert(pb_write(PB_NEXT,"game",4));assert(cb_campaign_boot()==-1);assert(pb_read(PB_NEXT,b,sizeof(b))==4);unlink(PB_NEXT);unlink(CB_ROOT "/request.txt");
 for(unsigned i=0;i<6;i++){snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);unlink(path);}
 request("absent");assert(cb_campaign_boot()==1);consume();assert(cb_campaign_boot()==-1);for(unsigned i=0;i<6;i++){snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);assert(pb_read(path,b,sizeof(b))==-1);}
 request("badmarker");assert(cb_campaign_boot()==1);consume();complete("different",0);assert(cb_campaign_boot()==-1);
 puts("PASS: automatic 144 stages, all PE/codec/format/flush combinations and trace overhead x3, exact restoration/absence, interrupted run, wrong session, external edits, pending program");
 return 0;
}
'''
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name);src=tmp/'check.c';src.write_text(CODE);exe=tmp/'check'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-misleading-indentation','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(ROOT),str(src),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],cwd=tmp,check=True)
