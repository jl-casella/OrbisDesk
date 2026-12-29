#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""vk_batch_stage (platform/ps4/pw_vk_stage.h, tools/wine_vk_batch_stage.py) against prospero-win's stream framing.

The lock, append and drain that the build puts in winevulkan run here with a stand-in encoder. --core is
prospero-win's wine/ps5."""
import argparse
import platform
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import wine_vk_batch_stage as stage

parser = argparse.ArgumentParser()
parser.add_argument('--core', type=Path, default=ROOT / 'upstream/prospero-win/wine/ps5')
core = parser.parse_args().core
if not (core / 'pw_vk_command_stream.c').is_file():
    print('SKIP: prospero-win sources missing at', core)
    raise SystemExit(0)

append = stage.APPEND[:stage.APPEND.index('static NTSTATUS pw_vk_batch_call_core')]
TEST = r'''
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "pw_vk_stage.h"
typedef int BOOL;typedef uint32_t DWORD;typedef int32_t LONG;typedef uint64_t UINT64;
#define CAPACITY 16384u
#define PW_VK_BATCH_GENERATED_OPCODE 8u
static struct pw_vk_stage stage;static uint64_t next_replay=1,enqueued_total;static UINT64 empty_collect_skips;
static unsigned char *scratch,*memory;static _Atomic LONG quiescing;static uint32_t opcode_mask=0x7f;
static BOOL cs_trace;static UINT64 cs_calls,cs_bytes,cs_last_report,cs_opcodes[9];
static _Atomic DWORD dead;static _Atomic unsigned retired;
static __thread DWORD self;
static DWORD GetCurrentThreadId(void){return self;}
static void SwitchToThread(void){sched_yield();}
static void Sleep(unsigned n){usleep(n);}
#define YieldProcessor() __asm__ volatile("pause")
#define InterlockedCompareExchange(p,a,b) ((void)(a),(void)(b),atomic_load(p))
static void cs_codec_report(void){}
struct call {uint32_t thread,index,size;int fixed;const unsigned char *data;};
static void *template_snapshot,*template_device_value;
#define template_device(c,a) template_device_value
static void retire_template(unsigned code,void *args){(void)code;(void)args;atomic_fetch_add(&retired,1);}
static int put(const struct call *c,unsigned char *wire,size_t room,size_t *bytes)
{
    if(12+c->size>room)return 0;
    memcpy(wire,c,12);if(c->size)memcpy(wire+12,c->data,c->size);*bytes=12+c->size;return 1;
}
static int encode(unsigned code,void *args,unsigned char *wire,size_t *bytes,uint32_t *op)
{
    const struct call *c=args;*bytes=0;*op=0;
    if(!code||!c->fixed)return 0;
    *op=1+c->index%7;return put(c,wire,4096,bytes);
}
static int pw_vk_generated_encode_templates(unsigned code,const void *args,void *wire,size_t room,size_t *bytes,void *a,void *b)
{(void)a;(void)b;return code&&put(args,wire,room,bytes);}
static BOOL thread_gone(DWORD tid){return tid==atomic_load(&dead);}
@STAGE@
@APPEND@
static uint32_t seed=7;static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static void reset(void)
{
    free(memory);memory=aligned_alloc(64,2*CAPACITY);memset(memory,0xa5,2*CAPACITY);
    pw_vk_stage_init(&stage,memory,memory+CAPACITY,CAPACITY);next_replay=1;self=1;atomic_store(&dead,0);atomic_store(&quiescing,0);
}
/* the bytes of a drain are the ones the original append writes for the same calls */
static struct pw_vk_stream_registry registry;static struct pw_vk_stream original;
static unsigned long compared;
static void compare(void)
{
    size_t bytes,records,seen;uint64_t before=next_replay;stage_collect(&bytes,&records);
    assert(bytes==original.used&&next_replay==before+records&&!memcmp(scratch,original.arena,bytes));
    assert(!pw_vk_stream_validate(scratch,bytes,&seen)&&seen==records);
    if(bytes)assert(enqueued_total==next_replay-1);
    compared+=records;original.used=0;
}
static void differential(void)
{
    static _Alignas(8) unsigned char arena[CAPACITY],data[20000],wire[CAPACITY];unsigned long full=0,alone=0;reset();
    pw_vk_stream_registry_init(&registry);assert(!pw_vk_stream_register(&registry,&original,arena,CAPACITY));
    for(unsigned i=0;i<150000;i++){
        uint32_t sizes[]={rnd()%200,rnd()%200,rnd()%5000,rnd()%64?rnd()%200:15000+rnd()%3000},code=5;size_t n;int got;
        struct call c={1,i,sizes[rnd()%16?rnd()%2:2+rnd()%2],rnd()%3!=0,data};
        for(unsigned k=0;k<8;k++)data[rnd()%sizeof(data)]=(unsigned char)rnd();
        while((got=stage_append(5,&c))==PW_VK_STREAM_FULL){assert(original.used+4096+32>CAPACITY);full++;compare();}
        if(got){assert(got==PW_VK_STREAM_INVALID);alone++;compare();continue;}
        if(c.fixed&&12+c.size<=4096){assert(put(&c,wire,sizeof(wire),&n));assert(!pw_vk_stream_append(&registry,&original,1+i%7,wire,(uint32_t)n));}
        else{memcpy(wire,&code,4);assert(put(&c,wire+4,sizeof(wire)-4,&n));assert(!pw_vk_stream_append(&registry,&original,8,wire,(uint32_t)n+4));}
        if(rnd()%200==0)compare();
    }
    compare();assert(compared>100000&&full>500&&alone>20);
    printf("PASS: %lu records, %lu full buffers, %lu calls by themselves: same bytes as the original append\n",compared,full,alone);
}
static void edges(void)
{
    unsigned char data[64]={1};struct call c={1,0,10,1,data};size_t bytes,records;uint32_t room;
    reset();stage_collect(&bytes,&records);assert(!bytes&&!records&&next_replay==1&&!atomic_load(&stage.owner));
    assert(stage_append(0,&c)==PW_VK_STREAM_INVALID&&!pw_vk_stage_pending(&stage)&&!atomic_load(&stage.owner)); /* not encodable */
    opcode_mask=1;c.fixed=0;assert(stage_append(5,&c)==PW_VK_STREAM_INVALID);opcode_mask=0x7f;c.fixed=1;
    assert(!stage_append(5,&c)&&pw_vk_stage_pending(&stage));
    atomic_store(&quiescing,1);assert(stage_append(5,&c)==PW_VK_STREAM_INVALID&&!atomic_load(&stage.owner));atomic_store(&quiescing,0);
    /* a thread that dies while it encodes: nothing of its record is left and the next one goes on */
    self=2;stage_lock();unsigned char *w=pw_vk_stage_payload(&stage,4096,&room);assert(w);memset(w-32,0xff,100);
    self=1;atomic_store(&dead,2);assert(!stage_append(5,&c)&&!atomic_load(&stage.owner));
    /* the same thread, after a fault inside its encode was handled above it */
    stage_lock();assert(!stage_append(5,&c)&&!atomic_load(&stage.owner));
    stage_collect(&bytes,&records);assert(records==3&&!pw_vk_stream_validate(scratch,bytes,&records)&&records==3&&next_replay==4);
    puts("PASS: empty, not encodable, quiescing, dead holder and own abandoned lock");
}
#define THREADS 6
#define EACH 30000
static _Atomic int live;static _Atomic uint32_t shared;static pthread_mutex_t gate=PTHREAD_MUTEX_INITIALIZER;
struct seen {uint32_t next[THREADS];uint32_t baton;uint64_t ticket;};static struct seen seen;
static int check(void *context,const struct pw_vk_stream_record *r)
{
    struct seen *s=context;uint32_t w[3],baton;const unsigned char *p=r->payload+(r->opcode==8?4:0);
    memcpy(w,p,12);memcpy(&baton,p+12,4);
    if(w[0]>=THREADS||w[1]!=s->next[w[0]]++||r->sequence<=s->ticket)return 1;
    s->ticket=r->sequence;
    /* a value handed from thread to thread never goes back: calls ordered by the program stay ordered */
    if(baton){if(baton<=s->baton)return 1;s->baton=baton;}
    for(uint32_t i=4;i<w[2];i++)if(p[12+i]!=(unsigned char)(w[1]+i))return 1;
    return 0;
}
static void drain(void)
{
    size_t bytes,records,done;pthread_mutex_lock(&gate);stage_collect(&bytes,&records);
    assert(!pw_vk_stream_replay(scratch,bytes,check,&seen,&done)&&done==records);pthread_mutex_unlock(&gate);
}
static pthread_mutex_t order=PTHREAD_MUTEX_INITIALIZER;
static void *produce(void *arg)
{
    unsigned id=(unsigned)(uintptr_t)arg;unsigned char data[300];self=id+10;
    for(uint32_t i=0;i<EACH;i++){
        uint32_t size=4+(i*7+id)%(i%50?90:290),baton=0;struct call c={id,i,size,(int)(i%3),data};int s;
        for(uint32_t k=4;k<size;k++)data[k]=(unsigned char)(i+k);
        /* half of the calls are ordered against the other threads by the program itself */
        if(i%2){pthread_mutex_lock(&order);baton=atomic_fetch_add(&shared,1)+1;}
        memcpy(data,&baton,4);
        while((s=stage_append(5,&c))){assert(s==PW_VK_STREAM_FULL);drain();}
        if(i%2)pthread_mutex_unlock(&order);
        if(i%997==1)drain();
    }
    atomic_fetch_sub(&live,1);return NULL;
}
static void threads(void)
{
    pthread_t t[THREADS];reset();memset(&seen,0,sizeof(seen));atomic_store(&shared,0);atomic_store(&live,THREADS);
    for(size_t i=0;i<THREADS;i++)assert(!pthread_create(&t[i],NULL,produce,(void *)i));
    self=99;while(atomic_load(&live)){drain();usleep(200);}
    for(size_t i=0;i<THREADS;i++)pthread_join(t[i],NULL);
    drain();for(size_t i=0;i<THREADS;i++)assert(seen.next[i]==EACH);
    printf("PASS: %d threads, %d calls each: complete, in each thread's order and in the order the program set\n",THREADS,EACH);
}
int main(void)
{
    differential();edges();threads();
    free(memory);return 0;
}
'''

with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    for name in ('pw_vk_command_stream.c', 'pw_vk_command_stream.h'):
        shutil.copyfile(core / name, work / name)
    shutil.copyfile(stage.HEADER, work / stage.HEADER.name)
    lock = stage.STAGE.replace('static BOOL thread_gone(DWORD tid);\n', '')
    (work / 'test.c').write_text(TEST.replace('@STAGE@', lock).replace('@APPEND@', append))
    flags = ['cc', '-std=gnu11', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-I' + str(work), str(work / 'test.c'),
             str(work / 'pw_vk_command_stream.c'), '-pthread', '-latomic']
    for label, extra in (('address,undefined', ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']),
                         ('thread', ['-fsanitize=thread'])):
        print('==', label, flush=True)
        subprocess.run([*flags, *extra, '-o', str(work / 'check')], check=True)
        launch = ['setarch', platform.machine(), '-R'] if label == 'thread' and shutil.which('setarch') else []
        subprocess.run([*launch, str(work / 'check')], check=True, timeout=300)
