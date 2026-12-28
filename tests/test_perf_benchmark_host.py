#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Statistics and the real campaign state machine, including interrupted boots."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[1]
CODE=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#define PB_STATE_ROOT "state"
#define PB_RESULT_ROOT "results"
#define PB_CONFIG "control.txt"
#define PB_NEXT "next.txt"
#include "native/hw_perf_benchmark.h"
#include "fixtures/win32/perfbench_stats.h"
static void request(const char *id){char b[256];int n=snprintf(b,sizeof(b),"session=%s\nwarmup_ms=2000\nmeasure_ms=8000\n",id);assert(pb_write(PB_STATE_ROOT "/request.txt",b,n));}
static void finish(const char *id,unsigned step){char b[256],p[256];int n=snprintf(b,sizeof(b),"session=%s\r\nstep=%u\r\nflags=%u\r\ncase=%s\r\nstatus=pass\r\n",id,step,pb_stage_flags(step),pb_workloads[step/3]);snprintf(p,sizeof(p),PB_RESULT_ROOT "/%s-s%02u.done",id,step);assert(pb_write(p,b,n));}
static void finish_focused(const char *id,unsigned step){struct pb_campaign c={.step=step,.suite=1,.repeats=3};char b[256],p[256];int n=snprintf(b,sizeof(b),"session=%s\nstep=%u\nflags=%u\ncase=%s\nstatus=pass\n",id,step,pb_campaign_flags(&c),pb_workloads[pb_case_index(&c)]);snprintf(p,sizeof(p),PB_RESULT_ROOT "/%s-s%02u.done",id,step);assert(pb_write(p,b,n));}
static void consume(void){char next[1024];assert(pb_read(PB_NEXT,next,sizeof(next))>0);assert(strstr(next,"perfbench64.exe\n--case\n"));assert(!unlink(PB_NEXT));}
int main(void){
 assert(!mkdir("state",0700));assert(!mkdir("results",0700));
 const char original[]="run=crysis-user\ntrace=1\nlimit=off\nfg=0\nsubmit_batch=1\n";
 assert(pb_write(PB_CONFIG,original,sizeof(original)-1));assert(pb_campaign_boot()==0);
 request("complete");
 for(unsigned step=0;step<15;step++){
   assert(pb_campaign_boot()==1);char text[512];assert(pb_read(PB_CONFIG,text,sizeof(text))>0);
   struct pb_campaign c={.step=step};strcpy(c.session,"complete");char expected[512];int n=pb_control(&c,expected,sizeof(expected));assert((int)strlen(text)==n&&!strcmp(text,expected));
   consume();finish("complete",step);
 }
 assert(pb_campaign_boot()==0);char got[4097];assert(pb_read(PB_CONFIG,got,sizeof(got))==(int)sizeof(original)-1&&!strcmp(got,original));
 assert(pb_read(PB_STATE_ROOT "/active.txt",got,sizeof(got))==-1);
 request("crashed");assert(pb_campaign_boot()==1);consume();assert(pb_campaign_boot()==-1);assert(pb_campaign_boot()==0);assert(pb_read(PB_CONFIG,got,sizeof(got))>0&&!strcmp(got,original));
 request("cancelled");assert(pb_campaign_boot()==1);consume();finish("wrong-session",0);assert(pb_campaign_boot()==-1);
 request("mismatched");assert(pb_campaign_boot()==1);consume();const char bad_done[]="session=mismatched\nstep=0\nflags=1\ncase=submit\nstatus=pass\n";assert(pb_write(PB_RESULT_ROOT "/mismatched-s00.done",bad_done,sizeof(bad_done)-1));assert(pb_campaign_boot()==-1);
 request("external");assert(pb_campaign_boot()==1);consume();finish("external",0);assert(pb_write(PB_CONFIG,"external\n",9));assert(pb_campaign_boot()==-1);assert(pb_read(PB_CONFIG,got,sizeof(got))==9&&!strcmp(got,"external\n"));
 request("deferred");assert(pb_write(PB_NEXT,"user-game\n",10));assert(pb_campaign_boot()==0);assert(pb_read(PB_NEXT,got,sizeof(got))==10);unlink(PB_NEXT);unlink(PB_STATE_ROOT "/request.txt");
 assert(pb_write(PB_STATE_ROOT "/request.txt","session=../../bad\nwarmup_ms=2\nmeasure_ms=8\n",42));assert(pb_campaign_boot()==-1);
 assert(!unlink(PB_CONFIG));request("absent");assert(pb_campaign_boot()==1);consume();assert(pb_campaign_boot()==-1);assert(pb_read(PB_CONFIG,got,sizeof(got))==-1);
 assert(pb_write(PB_CONFIG,original,sizeof(original)-1));
 const char focus_request[]="session=focused\nwarmup_ms=3000\nmeasure_ms=15000\nsuite=copy-onion\nrepeats=3\n";
 assert(pb_write(PB_STATE_ROOT "/request.txt",focus_request,sizeof(focus_request)-1));
 for(unsigned step=0;step<18;step++){
   assert(pb_campaign_boot()==1);char active[512],next[1024];assert(pb_read(PB_STATE_ROOT "/active.txt",active,sizeof(active))>0);
   struct pb_campaign state;assert(pb_parse(active,&state,1));assert(state.step==step&&state.suite==1&&state.repeats==3&&pb_stage_count(&state)==18);
   unsigned which=(step/3)%2?3:1;assert(pb_case_index(&state)==which);assert(pb_campaign_flags(&state)==(step%3==1?1u<<which:0));
   assert(pb_read(PB_NEXT,next,sizeof(next))>0);assert(strstr(next,which==1?"--case\ncopy\n":"--case\nupload\n"));
   consume();finish_focused("focused",step);
 }
 assert(pb_campaign_boot()==0);assert(pb_read(PB_CONFIG,got,sizeof(got))==(int)sizeof(original)-1&&!strcmp(got,original));
 const char *bad_requests[]={"session=bad\nwarmup_ms=2000\nmeasure_ms=8000\nsuite=other\n","session=bad\nwarmup_ms=2000\nmeasure_ms=8000\nrepeats=0\n","session=bad\nwarmup_ms=2000\nmeasure_ms=8000\nrepeats=6\n"};
 for(unsigned i=0;i<3;i++){char b[256];strcpy(b,bad_requests[i]);struct pb_campaign c;assert(!pb_parse(b,&c,0));}
 double values[100];for(unsigned i=0;i<100;i++)values[i]=100-i;struct pb_stats s=pb_statistics(values,100);
 assert(s.mean==50.5&&s.p50==50&&s.p95==95&&s.p99==99&&s.max==100&&s.over_50==51&&s.over_100==1);
 double tiny[]={250};s=pb_statistics(tiny,1);assert(s.p99==250&&s.over_250==1);
 s=pb_statistics(tiny,0);assert(s.mean==0&&s.p99==0);
 assert(pb_stage_flags(1)==1&&pb_stage_flags(4)==2&&pb_stage_flags(7)==4&&pb_stage_flags(10)==8&&pb_stage_flags(13)==16);
 puts("PASS: legacy 15 and focused 18 A/B/A stages, exact restoration, abort/mismatch paths, preserve external config/pending game, absent original, strict suites/repeats and percentiles");
}
'''
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name);src=tmp/'test.c';exe=tmp/'test';src.write_text(CODE)
    subprocess.run(['cc','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(ROOT),str(src),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],cwd=tmp,check=True)
