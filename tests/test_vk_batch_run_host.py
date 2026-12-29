#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""vk_batch_run (tools/wine_vk_batch_run.py) against the original ring, stream and collect() of prospero-win.

--core is prospero-win's wine/ps5 (default: upstream/prospero-win/wine/ps5). --bench also prints host timings; they
compare the two paths on this PC and are no PS4 result."""
import argparse
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from wine_vk_batch_hotpath import patch_batch_hotpath
import wine_vk_batch_run as run

parser = argparse.ArgumentParser()
parser.add_argument('--core', type=Path, default=ROOT / 'upstream/prospero-win/wine/ps5')
parser.add_argument('--bench', action='store_true')
options = parser.parse_args()
core = options.core
if not (core / 'pw_vk_spsc.c').is_file():
    print('SKIP: prospero-win sources missing at', core)
    raise SystemExit(0)

pe = run.patch_batch_pe(patch_batch_hotpath((core / 'vulkan/pw_vk_batch_pe.c').read_text()))
env = run.patch_batch_unix((core / 'vulkan/pw_vk_batch_unix.c').read_text())
assert 'pw_vk_stream_replay_validated:pw_vk_stream_replay' in env
for step, name in ((run.patch_spsc, 'pw_vk_spsc.c'), (run.patch_spsc_header, 'pw_vk_spsc.h')):
    text = step((core / name).read_text())
    try:
        step(text)
        raise AssertionError('patched twice: ' + name)
    except ValueError:
        pass
start = pe.index('static void collect(size_t *bytes,size_t *records)')
collect = pe[start:pe.index('\n}\n', start) + 3]
NAMES = sorted(set(re.findall(r'\bpw_vk_(?:spsc|stream)_\w+(?=\()', (core / 'pw_vk_spsc.c').read_text() +
                              (core / 'pw_vk_command_stream.c').read_text())))

TEST = r'''
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pw_vk_spsc.h"
int ref_pw_vk_spsc_init(struct pw_vk_spsc *,void *,size_t);
void ref_pw_vk_spsc_sequence_init(struct pw_vk_spsc_sequence *);
int ref_pw_vk_spsc_append(struct pw_vk_spsc_sequence *,struct pw_vk_spsc *,uint32_t,const void *,uint32_t);
int ref_pw_vk_spsc_take(struct pw_vk_spsc *,uint64_t,void *,size_t,size_t *);
int ref_pw_vk_stream_replay(const void *,size_t,pw_vk_stream_replay_fn,void *,size_t *);
typedef int BOOL;typedef uint32_t DWORD;typedef int32_t LONG;typedef uint64_t UINT64;
#define FALSE 0
#define TRUE 1
#define PW_VK_BATCH_ARENA 1024u
#define PW_VK_BATCH_SCRATCH 16384u
struct producer {struct pw_vk_spsc stream;_Alignas(8) unsigned char arena[PW_VK_BATCH_ARENA];};
static struct producer nodes[8];static size_t node_count;
static struct pw_vk_spsc_sequence stream_sequence;
static uint64_t next_replay=1,enqueued_total;static UINT64 empty_collect_skips;
static _Alignas(8) unsigned char scratch[PW_VK_BATCH_SCRATCH];
static BOOL batch_run;static unsigned yields;
static size_t producers(struct producer **list){size_t i;for(i=0;i<node_count;i++)list[i]=&nodes[i];return node_count;}
static void SwitchToThread(void){yields++;sched_yield();}
static void fatal_at(int line,long status){fprintf(stderr,"fatal line %d status %ld\n",line,status);abort();}
#define fatal() fatal_at(__LINE__,0)
#define wait_tick(...) do{(void)spins;(void)start;(void)reported;}while(0)
@COLLECT@
static uint32_t seed=1;static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static void reset(size_t n,int on)
{
    memset(nodes,0,sizeof(nodes));node_count=n;next_replay=1;batch_run=on;pw_vk_spsc_run_set(on);
    pw_vk_spsc_sequence_init(&stream_sequence);
    for(size_t i=0;i<n;i++)assert(!pw_vk_spsc_init(&nodes[i].stream,nodes[i].arena,PW_VK_BATCH_ARENA));
}
/* the same appends and drains through the original code and through the runs: same status, bytes, order and rings */
static void differential(void)
{
    static struct producer ref[4];static struct pw_vk_spsc_sequence ref_sequence;static unsigned char out[PW_VK_BATCH_SCRATCH],data[600];
    unsigned long records_seen=0,full=0,wraps=0;
    for(unsigned round=0;round<400;round++){
        size_t n=1+rnd()%4;uint64_t expected=1;reset(n,1);memset(ref,0,sizeof(ref));ref_pw_vk_spsc_sequence_init(&ref_sequence);
        for(size_t i=0;i<n;i++)assert(!ref_pw_vk_spsc_init(&ref[i].stream,ref[i].arena,PW_VK_BATCH_ARENA));
        size_t who=0;
        for(unsigned step=0;step<600;step++){
            if(rnd()%8==0)who=rnd()%n;
            uint32_t size=rnd()%16?rnd()%120:rnd()%600,op=1+rnd()%9;
            for(uint32_t k=0;k<size;k++)data[k]=(unsigned char)rnd();
            int a=pw_vk_spsc_append(&stream_sequence,&nodes[who].stream,op,size?data:NULL,size);
            int b=ref_pw_vk_spsc_append(&ref_sequence,&ref[who].stream,op,size?data:NULL,size);
            assert(a==b);if(a==PW_VK_STREAM_FULL)full++;else assert(!a);
            assert(!memcmp(nodes[who].arena,ref[who].arena,PW_VK_BATCH_ARENA));
            if((atomic_load(&nodes[who].stream.write)&1023)<32)wraps++;
            if(a==PW_VK_STREAM_FULL||rnd()%23==0){
                size_t bytes,records,total=0,count=0;collect(&bytes,&records);
                while(expected<atomic_load(&ref_sequence.next)){
                    int found=0;
                    for(size_t i=0;i<n;i++){size_t used;int s=ref_pw_vk_spsc_take(&ref[i].stream,expected,out+total,sizeof(out)-total,&used);
                        if(s==PW_VK_STREAM_PENDING)continue;
                        assert(!s);total+=used;count++;expected++;found=1;break;}
                    assert(found);
                }
                assert(bytes==total&&records==count&&next_replay==expected&&!memcmp(scratch,out,total));records_seen+=count;
                for(size_t i=0;i<n;i++)assert(atomic_load(&nodes[i].stream.read)==atomic_load(&ref[i].stream.read)&&atomic_load(&nodes[i].stream.write)==atomic_load(&ref[i].stream.write));
            }
        }
    }
    assert(records_seen>100000&&full>100&&wraps>100);
    printf("PASS: %lu records through both paths, %lu full rings: same bytes, order and ring state\n",records_seen,full);
}
/* limits: never past last, never past the room, gaps wait, damaged framing is refused with the ring untouched */
static void edges(void)
{
    unsigned char data[21]={1,2,3},out[1024];size_t bytes,records;struct pw_vk_spsc *s=&nodes[0].stream;
    reset(2,1);
    for(int i=0;i<5;i++)assert(!pw_vk_spsc_append(&stream_sequence,s,1,data,21));          /* 1..5, 56 bytes each */
    assert(!pw_vk_spsc_append(&stream_sequence,&nodes[1].stream,1,data,21));                /* 6 */
    assert(!pw_vk_spsc_append(&stream_sequence,s,1,data,21));                               /* 7 */
    assert(pw_vk_spsc_take_run(s,2,7,out,sizeof(out),&bytes,&records)==PW_VK_STREAM_INVALID); /* 1 was never taken */
    assert(pw_vk_spsc_take_run(&nodes[1].stream,1,7,out,sizeof(out),&bytes,&records)==PW_VK_STREAM_PENDING);
    assert(pw_vk_spsc_take_run(s,1,7,out,55,&bytes,&records)==PW_VK_STREAM_FULL&&!atomic_load(&s->read));
    assert(!pw_vk_spsc_take_run(s,1,2,out,sizeof(out),&bytes,&records)&&records==2&&bytes==112);
    assert(!pw_vk_spsc_take_run(s,3,7,out,111,&bytes,&records)&&records==1);
    assert(!pw_vk_spsc_take_run(s,4,7,out,sizeof(out),&bytes,&records)&&records==2);        /* stops before the gap */
    assert(pw_vk_spsc_take_run(s,6,7,out,sizeof(out),&bytes,&records)==PW_VK_STREAM_PENDING&&!bytes&&!records);
    assert(pw_vk_spsc_take_run(s,7,6,out,sizeof(out),&bytes,&records)==PW_VK_STREAM_PENDING);
    assert(!pw_vk_spsc_take_run(&nodes[1].stream,6,7,out,sizeof(out),&bytes,&records)&&records==1);
    assert(!pw_vk_spsc_take_run(s,7,7,out,sizeof(out),&bytes,&records)&&records==1);
    assert(pw_vk_spsc_take_run(s,8,99,out,sizeof(out),&bytes,&records)==PW_VK_STREAM_PENDING);
    /* every bit of both records' framing and padding: whatever the original refuses, a run refuses */
    unsigned refused=0;
    for(unsigned byte=0;byte<112;byte++)for(unsigned bit=0;bit<8;bit++){
        size_t used;int first,second=0,got;reset(1,1);s=&nodes[0].stream;
        for(int i=0;i<2;i++)assert(!pw_vk_spsc_append(&stream_sequence,s,1,data,21));
        nodes[0].arena[byte]^=1u<<bit;
        first=ref_pw_vk_spsc_take(s,1,out,sizeof(out),&used);if(!first)second=ref_pw_vk_spsc_take(s,2,out,sizeof(out),&used);
        atomic_store(&s->read,0);got=pw_vk_spsc_take_run(s,1,2,out,sizeof(out),&bytes,&records);
        if(first)assert(got==first&&!atomic_load(&s->read));
        else if(second==PW_VK_STREAM_INVALID)assert(got==PW_VK_STREAM_INVALID&&!atomic_load(&s->read));
        else if(second==PW_VK_STREAM_PENDING)assert(!got&&records==1);
        else assert(!got&&records==2);
        refused+=got!=0;
    }
    assert(refused>300);
    printf("PASS: run limits, gaps, room and %u damaged headers refused as the original does\n",refused);
}
static int sum(void *context,const struct pw_vk_stream_record *r)
{
    uint64_t *h=context;*h=*h*1099511628211u^r->sequence^r->opcode<<8^r->payload_bytes;
    for(uint32_t i=0;i<r->payload_bytes;i++)*h=*h*31+r->payload[i];
    return r->opcode==99;
}
static void replays(void)
{
    unsigned char data[40]={7};size_t bytes,records,a,b;uint64_t x=0,y=0;reset(1,1);
    for(unsigned i=0;i<10;i++)assert(!pw_vk_spsc_append(&stream_sequence,&nodes[0].stream,i==8?99:1+i,data,i*4));
    collect(&bytes,&records);assert(records==10);
    int p=ref_pw_vk_stream_replay(scratch,bytes,sum,&x,&a),q=pw_vk_stream_replay_validated(scratch,bytes,sum,&y,&b);
    assert(p==PW_VK_STREAM_REPLAY_FAILED&&p==q&&x==y&&a==b&&a==8);
    assert(pw_vk_stream_replay_validated(scratch,bytes-8,sum,&y,&b));scratch[0]^=1;
    assert(pw_vk_stream_replay_validated(scratch,bytes,sum,&y,&b)==PW_VK_STREAM_INVALID&&!b);
    puts("PASS: second pass runs the same records and still refuses bad bounds");
}
/* real producers and a concurrent drain */
static _Atomic unsigned live;enum {THREADS=6,EACH=@EACH@};
static void *produce(void *arg)
{
    size_t id=(size_t)arg;uint32_t payload[24];
    for(uint32_t i=0;i<EACH;){
        uint32_t words=2+(i*7+(uint32_t)id)%22;payload[0]=(uint32_t)id;payload[1]=i;for(uint32_t k=2;k<words;k++)payload[k]=i*k+(uint32_t)id;
        int s=pw_vk_spsc_append(&stream_sequence,&nodes[id].stream,1+(uint32_t)id,payload,words*4);
        if(s==PW_VK_STREAM_FULL){sched_yield();continue;}
        assert(!s);i++;
    }
    atomic_fetch_sub(&live,1);return NULL;
}
struct seen {uint32_t next[THREADS];uint64_t sequence;};
static int check(void *context,const struct pw_vk_stream_record *r)
{
    struct seen *s=context;uint32_t p[24];memcpy(p,r->payload,r->payload_bytes);
    assert(r->sequence==++s->sequence&&p[0]<THREADS&&r->opcode==1+p[0]&&p[1]==s->next[p[0]]);s->next[p[0]]++;
    assert(r->payload_bytes==4*(2+(p[1]*7+p[0])%22));for(uint32_t k=2;k<r->payload_bytes/4;k++)assert(p[k]==p[1]*k+p[0]);
    return 0;
}
static void threads(int on)
{
    pthread_t t[THREADS];struct seen seen={{0},0};size_t bytes,records,done;reset(THREADS,on);atomic_store(&live,THREADS);
    for(size_t i=0;i<THREADS;i++)assert(!pthread_create(&t[i],NULL,produce,(void *)i));
    for(;;){int last=!atomic_load(&live);collect(&bytes,&records);assert(!pw_vk_stream_replay(scratch,bytes,check,&seen,&done)&&done==records);if(last)break;}
    for(size_t i=0;i<THREADS;i++){pthread_join(t[i],NULL);assert(seen.next[i]==EACH);}
    printf("PASS: %d threads, %d records each, exact global order, vk_batch_run=%d\n",THREADS,EACH,on);
}
#ifdef BENCH
static double seconds(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (double)t.tv_sec+t.tv_nsec*1e-9;}
static int nothing(void *c,const struct pw_vk_stream_record *r){*(uint64_t *)c+=r->opcode;return 0;}
static void bench(void)
{
    unsigned char data[128]={1};uint64_t sink=0;
    for(size_t n=1;n<=8;n*=4)for(int repeat=0;repeat<2;repeat++)for(int on=0;on<2;on++){
        size_t bytes,records,done,total=0;double append=0,take=0,replay=0;reset(n,on);
        for(unsigned round=0;round<200000;round++){
            double a=seconds();for(unsigned i=0;i<10;i++)assert(!pw_vk_spsc_append(&stream_sequence,&nodes[n-1].stream,1,data,24+i*4));
            double b=seconds();collect(&bytes,&records);double c=seconds();
            pw_vk_stream_replay(scratch,bytes,nothing,&sink,&done);(on?pw_vk_stream_replay_validated:pw_vk_stream_replay)(scratch,bytes,nothing,&sink,&done);
            double d=seconds();append+=b-a;take+=c-b;replay+=d-c;total+=records;
        }
        printf("BENCH producers=%zu run=%d ns/record: append %.1f collect %.1f replay framing %.1f\n",n,on,append*1e9/total,take*1e9/total,replay*1e9/total);
    }
}
#endif
int main(void)
{
#ifdef BENCH
    bench();
#else
    differential();edges();replays();threads(0);threads(1);
#endif
    return 0;
}
'''

with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    for name in ('pw_vk_spsc.c', 'pw_vk_spsc.h', 'pw_vk_command_stream.c', 'pw_vk_command_stream.h'):
        step = {'pw_vk_spsc.c': run.patch_spsc, 'pw_vk_spsc.h': run.patch_spsc_header,
                'pw_vk_command_stream.c': run.patch_stream, 'pw_vk_command_stream.h': run.patch_stream_header}[name]
        (work / name).write_text(step((core / name).read_text()))
    prefix = ''.join('#define %s ref_%s\n' % (n, n) for n in NAMES)
    for name in ('pw_vk_spsc.c', 'pw_vk_command_stream.c'):
        (work / ('ref_' + name)).write_text(prefix + (core / name).read_text())
    (work / 'test.c').write_text(TEST.replace('@COLLECT@', collect).replace('@EACH@', '20000'))
    sources = [str(work / n) for n in ('test.c', 'pw_vk_spsc.c', 'pw_vk_command_stream.c', 'ref_pw_vk_spsc.c',
                                       'ref_pw_vk_command_stream.c')]
    flags = ['cc', '-std=gnu11', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-I' + str(work), *sources, '-pthread', '-latomic']
    for label, extra in (('address,undefined', ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']),
                         ('thread', ['-fsanitize=thread'])):
        print('==', label, flush=True)
        subprocess.run([*flags, *extra, '-o', str(work / 'check')], check=True)
        # ThreadSanitizer cannot start with the address randomisation of some kernels (WSL): off for that run only
        launch = ['setarch', platform.machine(), '-R'] if label == 'thread' and shutil.which('setarch') else []
        subprocess.run([*launch, str(work / 'check')], check=True, timeout=300)
    if options.bench:
        subprocess.run([*flags, '-DBENCH', '-Wno-unused-function', '-Wno-unused-variable', '-o', str(work / 'bench')], check=True)
        subprocess.run([str(work / 'bench')], check=True)
