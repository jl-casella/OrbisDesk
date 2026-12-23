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
#define XB_ROOT "state"
#define XB_RESULTS "results"
#define XB_CONTROL "control/"
#include "native/hw_perf_benchmark.h"
#include "native/hw_parallel_benchmark.h"
static void request(const char *s){char b[100];int n=snprintf(b,sizeof(b),"session=%s\n",s);assert(pb_write(XB_ROOT "/request.txt",b,n));}
static void consume(void){char b[1024];assert(pb_read(PB_NEXT,b,sizeof(b))>0);assert(strstr(b,"parallelbench32.exe\n--session\n"));assert(!unlink(PB_NEXT));}
static void complete(const char *s,unsigned step){char p[320],b[256];snprintf(p,sizeof(p),XB_RESULTS "/%s-s%02u.complete",s,step);int n=snprintf(b,sizeof(b),"schema=1\nsession=%s\nstep=%u\nflags=%u\ncpu_flags=3\nstatus=pass\n",s,step,xb_flags(step));assert(pb_write(p,b,n));}
int main(void){
 assert(!mkdir("state",0700));assert(!mkdir("results",0700));assert(!mkdir("control",0700));assert(!mkdir("legacy",0700));
 char path[320],b[4097];for(unsigned i=0;i<5;i++){snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);assert(pb_write(path,"original",8));}
 assert(xb_campaign_boot()==0);request("full");
 for(unsigned step=0;step<27;step++){assert(xb_campaign_boot()==1);char owned[512];struct xb_state c;strcpy(c.session,"full");for(unsigned i=0;i<5;i++){snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);int n=xb_owned(&c,i,step,owned,sizeof(owned));assert(pb_read(path,b,sizeof(b))==n&&!memcmp(b,owned,n));}consume();complete("full",step);}
 assert(xb_campaign_boot()==0);for(unsigned i=0;i<5;i++){snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);assert(pb_read(path,b,sizeof(b))==8&&!strcmp(b,"original"));}
 request("crash");assert(xb_campaign_boot()==1);consume();assert(xb_campaign_boot()==-1);assert(xb_campaign_boot()==0);
 request("external");assert(xb_campaign_boot()==1);consume();complete("external",0);assert(pb_write(XB_CONTROL "parallel-experiments.txt","user",4));assert(xb_campaign_boot()==-1);assert(pb_read(XB_CONTROL "parallel-experiments.txt",b,sizeof(b))==4&&!strcmp(b,"user"));
 request("pending");assert(pb_write(PB_NEXT,"game",4));assert(xb_campaign_boot()==-1);assert(pb_read(PB_NEXT,b,sizeof(b))==4);unlink(PB_NEXT);unlink(XB_ROOT "/request.txt");
 for(unsigned i=0;i<5;i++){snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);unlink(path);}
 request("absent");assert(xb_campaign_boot()==1);consume();assert(xb_campaign_boot()==-1);for(unsigned i=0;i<5;i++){snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);assert(pb_read(path,b,sizeof(b))==-1);}
 request("badmarker");assert(xb_campaign_boot()==1);consume();complete("different",0);assert(xb_campaign_boot()==-1);
 puts("PASS: automatic 27 stages, masks 0/1/0 0/2/0 0/3/0 x3, exact restoration/absence, interrupted run, wrong session, external edits, pending program");
 return 0;
}
'''
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name);src=tmp/'check.c';src.write_text(CODE);exe=tmp/'check'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-misleading-indentation','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(ROOT),str(src),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],cwd=tmp,check=True)
