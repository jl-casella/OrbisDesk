#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Behavioral host tests of actual config, runtime and transformed pinned Mesa functions."""
from pathlib import Path
import argparse
import importlib.util
import json
import subprocess
import tarfile
import tempfile

ROOT=Path(__file__).resolve().parents[1]


def module(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    value=importlib.util.module_from_spec(spec);spec.loader.exec_module(value);return value


def function(text,name):
    at=text.index(name+'(');begin=text.rfind('\n',0,at)+1
    opening=text.index('{',at);depth=1;end=opening+1
    while depth:
        if text[end]=='{':depth+=1
        if text[end]=='}':depth-=1
        end+=1
    return text[begin:end]


def compile_run(work,name,source,args=()):
    path=work/(name+'.c');path.write_text(source)
    binary=work/name
    subprocess.run(['cc','-std=c11','-D_GNU_SOURCE','-Wall','-Wextra','-Werror=implicit-function-declaration','-Wno-unused-function','-Wno-unused-variable',
        '-fsanitize=address,undefined','-fno-omit-frame-pointer','-g','-pthread',
        '-I'+str(ROOT/'platform/ps4'),'-I'+str(ROOT/'native'),str(path),'-o',str(binary)],check=True)
    subprocess.run([str(binary),*map(str,args)],check=True)


CONFIG=r'''
#include <assert.h>
#include "hw_perf_experiments.h"
int main(void) {
 const char *valid="run=all\nsubmit_batch=1\ncopy_coalesce=1\nstream_updates=1\nupload_onion=1\nwait_spin=1\nlimit=off\nfg=0\ntrace=1\n";
 struct hw_perf_experiments c={0};FILE *f=fmemopen((void*)valid,strlen(valid),"r");
 assert(hw_perf_experiments_parse(f,&c));fclose(f);assert(c.flags==31&&c.limit==0&&c.fg==0&&c.trace&&c.active&&!c.thread_prio);
 const char *prio="run=p\nthread_prio=1\n";f=fmemopen((void*)prio,strlen(prio),"r");assert(hw_perf_experiments_parse(f,&c));fclose(f);assert(c.thread_prio==1&&c.flags==31&&!strcmp(c.run,"p"));
 const char *bad[]={"submit_batch=2\n","run=../bad\n","trace=1\ntrace=0\n","limit=31\n","unknown=1\n","thread_prio=2\n","thread_prio=1\nthread_prio=1\n","fg=display\n"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {c.flags=123;f=fmemopen((void*)bad[i],strlen(bad[i]),"r");assert(!hw_perf_experiments_parse(f,&c));fclose(f);assert(c.flags==123);}
 for(unsigned mask=0;mask<256;mask++) {char text[256];snprintf(text,sizeof(text),"submit_batch=%u\ncopy_coalesce=%u\nstream_updates=%u\nupload_onion=%u\nwait_spin=%u\npipe_switch=%u\nraster_8rb=%u\nfast_qpc=%u\n",!!(mask&1),!!(mask&2),!!(mask&4),!!(mask&8),!!(mask&16),!!(mask&32),!!(mask&64),!!(mask&128));f=fmemopen(text,strlen(text),"r");assert(hw_perf_experiments_parse(f,&c));fclose(f);assert(c.flags==mask&&c.limit==-1&&c.fg==-1);}
 /* not a graphics backend flag: apart from the mask, on unless turned off */
 assert(c.vk_batch_run);f=fmemopen("vk_batch_run=0\n",15,"r");assert(hw_perf_experiments_parse(f,&c));fclose(f);assert(!c.vk_batch_run&&c.flags==31);
 f=fmemopen("vk_batch_run=1\n",15,"r");assert(hw_perf_experiments_parse(f,&c));fclose(f);assert(c.vk_batch_run&&c.flags==31);
 assert(c.vk_batch_stage);f=fmemopen("vk_batch_stage=0\n",17,"r");assert(hw_perf_experiments_parse(f,&c));fclose(f);assert(!c.vk_batch_stage&&c.vk_batch_run&&c.flags==31);
 f=fmemopen("vk_batch_stage=2\n",17,"r");assert(!hw_perf_experiments_parse(f,&c));fclose(f);
 f=fmemopen("vk_batch_stage=1\n",17,"r");assert(hw_perf_experiments_parse(f,&c));fclose(f);assert(c.vk_batch_stage&&c.vk_batch_run&&c.flags==31);
 f=fmemopen("vk_batch_run=2\n",15,"r");assert(!hw_perf_experiments_parse(f,&c));fclose(f);
 hw_perf_experiments_export(&c);assert(!strcmp(getenv("PW_VK_BATCH_RUN"),"1")&&!strcmp(getenv("PW_VK_BATCH_STAGE"),"1"));c.active=0;hw_perf_experiments_export(&c);assert(!strcmp(getenv("PW_VK_BATCH_RUN"),"0")&&!strcmp(getenv("PW_VK_BATCH_STAGE"),"0"));
 puts("PASS: all 256 configurations, defaults and transactional rejection");
}
'''

RUNTIME=r'''
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <assert.h>
#include <errno.h>
static uint64_t now=1,reads;
uint64_t sceKernelGetProcessTime(void) {reads++;return now;}
int pw_vk_pthread_once(pthread_once_t *once,void (*fn)(void)) {return pthread_once(once,fn);}
#include "pw_perf_experiments.inc.c"
int main(int argc,char **argv) {
 assert(argc==2);setenv("ORBIS_PERF_FLAGS",argv[1],1);
 setenv("ORBIS_PERF_TRACE",!strcmp(argv[1],"0")?"0":"1",1);
 setenv("ORBIS_PERF_LIMIT","0",1);setenv("ORBIS_PERF_FG","0",1);
 assert(pw_exp_limit(30)==0&&pw_exp_fg(1)==0);
 if(!strcmp(argv[1],"0")) {assert(!pw_exp_clock());pw_exp_event(PW_EXP_COPY,4,8);pw_exp_frame();assert(!reads&&!exp_counts[PW_EXP_COPY]);}
 else {assert(pw_exp_enabled(31));pw_exp_event(PW_EXP_COPY,4,8);pw_exp_event(PW_EXP_COPY,8,4);assert(exp_counts[PW_EXP_COPY]==2&&exp_work[PW_EXP_COPY]==12&&exp_ns[PW_EXP_COPY]==12&&exp_max[PW_EXP_COPY]==8);errno=EIO;pw_exp_frame();now+=5000001;pw_exp_frame();assert(errno==EIO&&exp_frames==2);}
 puts("PASS: runtime flags, diagnostics-off clock bypass, counters and pacing overrides");
}
'''

COPY_PRE=r'''
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdbool.h>
#define __PS4__ 1
#include "pw_perf_experiments.h"
static unsigned mask,copies;static uint64_t bytes;
int pw_exp_enabled(unsigned flag) {return !!(mask&flag);}
void pw_exp_event(unsigned k,uint64_t w,uint64_t ns){(void)k;(void)w;(void)ns;}
enum radv_copy_flags {COPY_FLAGS=0};
struct vkbuffer {uint64_t addr;};
struct radv_buffer {struct vkbuffer vk;void *bo;};
struct radv_cmd_stream {void *b;};struct ws {};
struct radv_device {struct ws *ws;};struct radv_cmd_buffer {struct radv_cmd_stream *cs;int qf;struct {void *upload_bo;} upload;};
typedef struct radv_cmd_buffer *VkCommandBuffer;
typedef struct {void *pNext;uint64_t srcOffset,dstOffset,size;} VkBufferCopy2;
typedef struct {void *pNext;struct radv_buffer *srcBuffer,*dstBuffer;unsigned regionCount;VkBufferCopy2 *pRegions;} VkCopyBufferInfo2;
#define VK_FROM_HANDLE(type,name,value) struct type *name=value
static struct radv_device device;
static struct radv_device *radv_cmd_buffer_device(struct radv_cmd_buffer *c){(void)c;return &device;}
static enum radv_copy_flags radv_get_copy_flags_from_bo(void *b){(void)b;return COPY_FLAGS;}
static void radv_suspend_conditional_rendering(struct radv_cmd_buffer *c){(void)c;}
static void radv_resume_conditional_rendering(struct radv_cmd_buffer *c){(void)c;}
static void radv_cs_add_buffer(struct ws *w,void *b,void *bo){(void)w;(void)b;(void)bo;}
static uint64_t vk_buffer_address(struct vkbuffer *b,uint64_t offset){return b->addr+offset;}
static unsigned char output[256],input[256];
static void radv_copy_memory(struct radv_cmd_buffer *c,uint64_t src,uint64_t dst,uint64_t n,enum radv_copy_flags a,enum radv_copy_flags b){(void)c;(void)a;(void)b;copies++;bytes+=n;assert(src+n<=256&&dst+n<=256);for(uint64_t i=0;i<n;i++)output[dst+i]=input[src+i];}
enum {RADV_BUFFER_UPDATE_THRESHOLD=1024,RADV_QUEUE_TRANSFER=1};
static unsigned inline_count,upload_count;
static uint64_t radv_buffer_get_va(void *b){(void)b;return 0;}
static void radv_update_memory_cp(struct radv_cmd_buffer *c,uint64_t va,const void *data,uint64_t size){(void)c;inline_count++;memcpy(output+va,data,size);}
static void radv_cmd_buffer_upload_data(struct radv_cmd_buffer *c,uint64_t size,const void *data,uint32_t *offset){(void)c;upload_count++;memcpy(input,data,size);*offset=0;}
#define VKAPI_ATTR void
#define VKAPI_CALL
'''

COPY_MAIN=r'''
int main(void) {
 struct radv_buffer src={{0},0},dst={{0},0};struct radv_cmd_stream cs={0};struct radv_cmd_buffer cb={.cs=&cs};
 VkBufferCopy2 regions[3]={{0,0,16,16},{0,16,32,16},{0,32,48,16}};
 VkCopyBufferInfo2 info={NULL,&src,&dst,3,regions};for(unsigned i=0;i<256;i++)input[i]=(unsigned char)i;
 for(mask=0;mask<=2;mask+=2){copies=bytes=0;radv_CmdCopyBuffer2(&cb,&info);assert(copies==(mask?1:3)&&bytes==48);for(unsigned i=0;i<48;i++)assert(output[i+16]==input[i]);}
 info.pNext=(void*)1;copies=0;radv_CmdCopyBuffer2(&cb,&info);assert(copies==3);info.pNext=NULL;
 regions[1].pNext=(void*)1;copies=0;radv_CmdCopyBuffer2(&cb,&info);assert(copies==3);
 regions[1].pNext=0;regions[1].dstOffset=80;copies=0;radv_CmdCopyBuffer2(&cb,&info);assert(copies==3);
 info.srcBuffer=info.dstBuffer;copies=0;radv_CmdCopyBuffer2(&cb,&info);assert(copies==3);
 unsigned char data[32];memset(data,73,sizeof(data));
 for(mask=0;mask<32;mask++) {
  for(cb.qf=0;cb.qf<=1;cb.qf++) {inline_count=upload_count=0;memset(output,0,sizeof(output));
   radv_update_memory(&cb,128,sizeof(data),data,COPY_FLAGS);
   assert(!memcmp(output+128,data,sizeof(data)));
   assert(upload_count==((mask&PW_EXP_STREAM_UPDATES)||cb.qf==RADV_QUEUE_TRANSFER?1u:0u));
   assert(inline_count+upload_count==1);
  }
 }
 puts("PASS: actual Mesa copy function, equivalent bytes, contiguous/gapped/pNext/same-buffer regions");
 puts("PASS: actual update function uses original uploader, preserves bytes in every mask and queue");
}
'''

SUBMIT_PRE=r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <assert.h>
#include "pw_perf_experiments.h"
static unsigned mask,calls,seen,flips,recorded,sleeps;static int error;
static uint64_t clock_ns,completed,ready_at;
static jmp_buf stopped;
int pw_exp_enabled(unsigned f){return !!(mask&f);}
uint64_t pw_exp_clock(void){return ++clock_ns;}
void pw_exp_event(unsigned k,uint64_t work,uint64_t ns){(void)k;(void)work;(void)ns;}
typedef struct device {
 int (*submit)(unsigned,void**,uint32_t*,void**,uint32_t*);
 int (*submit_and_flip)(unsigned,void**,uint32_t*,void**,uint32_t*,int,unsigned,unsigned,int64_t);
 int (*submit_done)(void);uint64_t last_seq,fence;
} ac_drm_device;
#define PS4_JOB_RING 128
struct ps4_job {ac_drm_device *dev;bool flip;unsigned num_ibs;void *dcb[68];uint32_t dcb_sizes[68];uint64_t seq,queued_ns;uint32_t ctx_id;int video;unsigned buffer,mode;int64_t arg;};
static struct ps4_job ps4_jobs[PS4_JOB_RING];static unsigned ps4_job_head,ps4_job_tail;
static int ps4_job_lock,ps4_job_ready,ps4_job_space;
static void pthread_mutex_lock(int *p){(void)p;}static void pthread_mutex_unlock(int *p){(void)p;}
static void pthread_cond_wait(int *a,int *b){(void)a;(void)b;assert(ps4_job_head==ps4_job_tail);longjmp(stopped,1);}
static void pthread_cond_broadcast(int *p){(void)p;}
static void pthread_cond_signal(int *p){(void)p;}
static void ps4_boost_thread(void){}
static void ps4_log(const char *s,...){(void)s;}
static void ps4_fence_at_least(ac_drm_device *d,uint64_t seq){if(d->fence<seq)d->fence=seq;}
static void pw_gpu_record(ac_drm_device *d,uint64_t seq,int r){(void)d;(void)seq;assert(r==error);recorded++;}
static int64_t os_time_get_nano(void){clock_ns+=1000;return clock_ns;}
static int done(void){return 0;}
static int submit(unsigned n,void **dcb,uint32_t *sizes,void **ccb,uint32_t *ccbs){(void)ccb;(void)ccbs;calls++;for(unsigned i=0;i<n;i++){assert((uintptr_t)dcb[i]==++seen);assert(sizes[i]==4);}return error;}
static int flip(unsigned n,void **d,uint32_t *s,void **c,uint32_t *cs,int v,unsigned b,unsigned m,int64_t a){(void)v;(void)b;(void)m;(void)a;flips++;return submit(n,d,s,c,cs);}
static void enqueue(ac_drm_device *d,unsigned seq,unsigned n,int isflip){struct ps4_job *j=&ps4_jobs[ps4_job_tail++%PS4_JOB_RING];memset(j,0,sizeof(*j));j->dev=d;j->seq=seq;j->num_ibs=n;j->flip=isflip;static unsigned id; if(seq==1)id=0;for(unsigned k=0;k<n;k++){j->dcb[k]=(void*)(uintptr_t)++id;j->dcb_sizes[k]=4;}}
static void reset(void){calls=seen=flips=recorded=0;ps4_job_head=ps4_job_tail=126;error=0;}
static uint64_t ps4_completed(ac_drm_device *d){(void)d;return clock_ns>=ready_at?completed:0;}
static void ps4_sleep(ac_drm_device *d){(void)d;sleeps++;clock_ns+=1000000;}
static void ps4_report_hang(ac_drm_device *d,uint64_t s){(void)d;(void)s;}
static void ps4_wait_stats_report(int64_t n){(void)n;}
static struct {uint64_t waits,wait_ns;} s_wait_stats;
static void _mm_pause(void){}
'''

SUBMIT_MAIN=r'''
static void run(void){if(!setjmp(stopped))ps4_submit_thread(NULL);assert(ps4_job_head==ps4_job_tail);}
int main(void){
 ac_drm_device a={submit,flip,done,0,0},b=a;
 for(unsigned on=0;on<32;on++){
  reset();mask=on;enqueue(&a,1,2,0);enqueue(&a,2,2,0);enqueue(&a,3,2,0);run();assert(calls==(on&PW_EXP_SUBMIT_BATCH?1u:3u)&&seen==6&&recorded==3);
  reset();enqueue(&a,1,2,0);enqueue(&a,2,2,1);enqueue(&a,3,2,0);run();assert(calls==3&&flips==1&&recorded==2);
  reset();enqueue(&a,1,2,0);enqueue(&b,2,2,0);run();assert(calls==2);
  /* one shared device: another context may be another program */
  reset();enqueue(&a,1,2,0);enqueue(&a,2,2,0);enqueue(&a,3,2,0);ps4_jobs[(ps4_job_tail-1)%PS4_JOB_RING].ctx_id=1;run();assert(calls==(on&PW_EXP_SUBMIT_BATCH?2u:3u)&&seen==6&&recorded==3);
  reset();enqueue(&a,1,40,0);enqueue(&a,2,40,0);run();assert(calls==2&&seen==80);
  reset();for(unsigned seq=1;seq<=9;seq++)enqueue(&a,seq,1,0);run();assert(calls==(on&PW_EXP_SUBMIT_BATCH?2u:9u)&&recorded==9);
  reset();enqueue(&a,1,2,0);enqueue(&a,2,2,0);error=-5;a.fence=0;run();assert(a.fence==2&&recorded==2);
  mask=on;clock_ns=0;ready_at=500000;completed=1;sleeps=0;assert(ps4_wait_seq(&a,1,INT64_MAX));assert(clock_ns>=ready_at&&sleeps>0);
  clock_ns=0;ready_at=500000;completed=1;sleeps=0;assert(!ps4_wait_seq(&a,1,10000));assert(clock_ns>=10000&&!sleeps);
  clock_ns=0;ready_at=0;completed=1;sleeps=0;assert(ps4_wait_seq(&a,1,INT64_MAX)&&!sleeps);
 }
 puts("PASS: actual submit/wait functions, FIFO, wrap, flip/device/context boundaries, capacity, errors and deadlines");
}
'''

MEMORY_PRE=r'''
#define AMDGPU_GEM_DOMAIN_VRAM 1
#define AMDGPU_GEM_DOMAIN_GTT 2
#define AMDGPU_GEM_CREATE_CPU_GTT_USWC 4
#define PS4_WC_GARLIC 3
#define PS4_WB_ONION 0
struct memory_bo {uint64_t size;bool write_combined;};
struct memory_request {unsigned preferred_heap,flags;};
static int select_type(struct memory_bo *bo,struct memory_request *req) {
'''
MEMORY_MAIN=r'''
int main(void) {
 struct memory_bo bo;struct memory_request req;
 for(mask=0;mask<32;mask++) {
  bo.size=256*1024;req=(struct memory_request){AMDGPU_GEM_DOMAIN_GTT,AMDGPU_GEM_CREATE_CPU_GTT_USWC};
  assert(select_type(&bo,&req)==(mask&PW_EXP_UPLOAD_ONION?PS4_WB_ONION:PS4_WC_GARLIC));
  bo.size++;assert(select_type(&bo,&req)==PS4_WC_GARLIC);
  bo.size=4096;req.preferred_heap=AMDGPU_GEM_DOMAIN_VRAM;assert(select_type(&bo,&req)==PS4_WC_GARLIC);
  req=(struct memory_request){AMDGPU_GEM_DOMAIN_GTT,0};assert(select_type(&bo,&req)==PS4_WB_ONION);
 }
 puts("PASS: actual memory policy, eligibility, size boundary and all 32 masks");
}
'''


def main():
    parser=argparse.ArgumentParser();parser.add_argument('--archive',type=Path,required=True)
    parser.add_argument('--crema',type=Path,required=True);args=parser.parse_args()
    patch=module('perf_patch',ROOT/'tools/vk-h0/patch-mesa-perf-experiments.py')
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp)
        with tarfile.open(args.archive) as archive:
            buffer=archive.extractfile('mesa-26.0.8/src/amd/vulkan/meta/radv_meta_buffer.c').read().decode()
            commands=archive.extractfile('mesa-26.0.8/src/amd/vulkan/radv_cmd_buffer.c').read().decode()
        patched=patch.patch_buffer(buffer)
        assert patch.patch_buffer(patched)==patched
        assert patch.patch_commands(patch.patch_commands(commands))==patch.patch_commands(commands)
        try:patch.patch_buffer(buffer.replace('region->size, src_copy_flags','region->size+1, src_copy_flags'))
        except ValueError:pass
        else:raise AssertionError('context mismatch accepted')
        compile_run(work,'config',CONFIG)
        compile_run(work,'runtime',RUNTIME,('0',));subprocess.run([str(work/'runtime'),'31'],check=True);subprocess.run([str(work/'runtime'),'255'],check=True)
        # The extraction includes the function's name/signature; the return declaration is supplied here.
        compile_run(work,'copy',COPY_PRE+'\nvoid\n'+function(patched,'radv_CmdCopyBuffer2')+
                    '\nvoid\n'+function(patched,'radv_update_memory')+COPY_MAIN)
        mesa=work/'mesa';common=mesa/'src/amd/common';common.mkdir(parents=True)
        winsys=common/'ac_ps4_drm.c';winsys.write_text(args.crema.read_text())
        subprocess.run(['python3',str(ROOT/'tools/vk-h0/patch-crema-telemetry.py'),str(winsys)],check=True)
        transformed=patch.patch_winsys(winsys.read_text());assert patch.patch_winsys(transformed)==transformed
        compile_run(work,'submit',SUBMIT_PRE+'\nstatic void *\n'+function(transformed,'ps4_submit_thread')+
                    '\nstatic bool\n'+function(transformed,'ps4_wait_seq')+SUBMIT_MAIN)
        at=transformed.index('   int type = (req->preferred_heap')
        selection=transformed[at:transformed.index('   const uint64_t align =',at)]
        compile_run(work,'memory',SUBMIT_PRE+MEMORY_PRE+selection+'\nreturn type;\n}\n'+MEMORY_MAIN)
        # Exercise the real historical-log parser and the complete combination generator.
        ana=module('perf_analysis',ROOT/'tools/perf-experiments.py')
        matrix=work/'matrix';assert ana.matrix(matrix)['runs']==128
        data=json.loads((matrix/'matrix.json').read_text());assert len({r['run'] for r in data['runs']})==128
        log=work/'run.log';log.write_text('W303 app_version=05.77\nPWPERF window_ms=5000 frames=100 frame_us_max=200000 compiles=2 compile_ms=600 gpu_busy_pct=25 end_us=10000000\n')
        result=ana.analyse(log,5,10);assert result['source_fps']==20 and result['max_frame_ms']==200
        assert result['identity']=='legacy_or_incomplete_identity';assert not ana.analyse(log,6,10)['windows']
        print('PASS: pinned patch context, matrix and legacy evidence analysis')


if __name__=='__main__':main()
