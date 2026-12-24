#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Sanitized behavioral checks of the real lock and pure PE sync leaf."""
from pathlib import Path
import subprocess
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[1]
SOURCE = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include "pw_ntsync.inc.c"
typedef void *HANDLE;
typedef int32_t LONG;
#define SYNCHRONIZE 0x100000u
#define EVENT_MODIFY_STATE 2u
#define SEMAPHORE_MODIFY_STATE 2u
#define MUTANT_QUERY_STATE 1u
#define INPROC_SYNC_CACHE_ENTRIES 4u
#define INPROC_SYNC_CACHE_BLOCK_SIZE 128u
struct inproc_sync {LONG refcount;int fd;unsigned access;unsigned short type,closed;};
static struct inproc_sync block[INPROC_SYNC_CACHE_BLOCK_SIZE];
static struct inproc_sync *inproc_sync_cache[INPROC_SYNC_CACHE_ENTRIES]={block};
static int inproc_device_fd=PW_NTSYNC_DEVICE_ID;
static unsigned inproc_sync_handle_to_index(HANDLE handle,unsigned *entry) {
 unsigned value=(unsigned)(uintptr_t)handle/4;*entry=value/INPROC_SYNC_CACHE_BLOCK_SIZE;return value%INPROC_SYNC_CACHE_BLOCK_SIZE;
}
int pthread_getthreadid_np(void) {return (int)syscall(SYS_gettid);}
#include "pw_pe_sync_native.inc.c"
static volatile sig_atomic_t delivered,deferred;
static void handler(int signal) {if(pw_sync_perf_defer(signal==SIGQUIT?1:2))deferred++;else delivered++;}
static long total;
static void *worker(void *arg) {
 (void)arg;
 for(unsigned i=0;i<20000;i++) {
  pw_ntsync_lock();total++;
  if(!(i%16)) {pw_ntsync_lock();assert(pw_lock_depth==2);pw_ntsync_unlock();}
  pw_ntsync_unlock();
 }
 return NULL;
}
static int event(int manual,int signaled) {struct ntsync_event_args a={manual,signaled};return pw_ntsync_ioctl_server(PW_NTSYNC_DEVICE_ID,NTSYNC_IOC_CREATE_EVENT,&a);}
static int mutex(void) {struct ntsync_mutex_args a={0};return pw_ntsync_ioctl_server(PW_NTSYNC_DEVICE_ID,NTSYNC_IOC_CREATE_MUTEX,&a);}
static int semaphore(unsigned count,unsigned max) {struct ntsync_sem_args a={count,max};return pw_ntsync_ioctl_server(PW_NTSYNC_DEVICE_ID,NTSYNC_IOC_CREATE_SEM,&a);}
static void bind(unsigned handle,int id) {
 struct inproc_sync *c=&block[handle/4];assert(!c->refcount);assert(pw_ntsync_dup(id)==id);
 c->fd=id;c->access=0xffffffffu;c->type=0;__atomic_store_n(&c->closed,0,__ATOMIC_RELAXED);__atomic_store_n(&c->refcount,1,__ATOMIC_RELEASE);
}
static int call(unsigned op,unsigned count,const unsigned *handles,int all,unsigned owner,unsigned argument,struct pw_pe_sync_request *r) {
 *r=(struct pw_pe_sync_request){.op=op,.count=count,.all=all,.owner=owner,.argument=argument};
 for(unsigned i=0;i<count&&i<PW_SYNC_MAX;i++)r->handles[i]=handles[i];
 int answer=pw_pe_sync_leaf(&pw_pe_context,r);assert(!pw_sync_guard);
 if(r->cleanup_count||r->deferred)assert(pw_sync_pe_cleanup(r));
 return answer;
}
static unsigned mixed_value;
static void *mixed_worker(void *value) {
 unsigned n=(unsigned)(uintptr_t)value,owner=100+n;int id=block[4].fd;
 struct pw_pe_sync_context *context=pw_sync_pe_context();assert(context);
 for(unsigned i=0;i<5000;i++) {
  struct pw_pe_sync_request r={.op=PW_PE_WAIT,.count=1,.owner=owner,.handles={16}};
  int done=n<2?pw_pe_sync_leaf(context,&r):0;
  if(r.cleanup_count||r.deferred)assert(pw_sync_pe_cleanup(&r));
  if(!done) {struct ntsync_wait_args a={.timeout=UINT64_MAX,.objs=(uintptr_t)&id,.count=1,.owner=owner};assert(!pw_ntsync_ioctl_client(PW_NTSYNC_DEVICE_ID,NTSYNC_IOC_WAIT_ANY,&a));}
  mixed_value++;
  r=(struct pw_pe_sync_request){.op=PW_PE_MUTEX_RELEASE,.count=1,.owner=owner,.handles={16}};
  done=n<2?pw_pe_sync_leaf(context,&r):0;
  if(r.cleanup_count||r.deferred)assert(pw_sync_pe_cleanup(&r));
  if(!done) {struct ntsync_mutex_args a={.owner=owner};assert(!pw_ntsync_ioctl_client(id,NTSYNC_IOC_MUTEX_UNLOCK,&a));}
 }
 return NULL;
}
int main(int argc,char **argv) {
 assert(argc==2||argc==3);unsigned mode=(unsigned)atoi(argv[1]);assert(pw_sync_perf_valid(mode));
 for(unsigned mask=0;mask<8;mask++) {
  char text[128];unsigned parsed=99;
  snprintf(text,sizeof(text),"version=1\natomic_lock=%u\ndefer_signals=%u\npe_fast_sync=%u\n",!!(mask&1),!!(mask&2),!!(mask&4));
  assert(pw_sync_perf_parse(text,strlen(text),&parsed)&&parsed==mask);
  assert(pw_sync_perf_valid(mask)==(mask==0||mask==1||mask==3||mask==7));
 }
 const char *bad[]={"version=1\n","version=2\natomic_lock=0\ndefer_signals=0\npe_fast_sync=0\n","version=1\natomic_lock=0\ndefer_signals=0\npe_fast_sync=0\natomic_lock=0\n"};
 for(unsigned i=0;i<3;i++){unsigned untouched=99;assert(!pw_sync_perf_parse(bad[i],strlen(bad[i]),&untouched)&&untouched==99);}
 unsigned configured=argc==3?(unsigned)atoi(argv[2]):mode;
 FILE *control=fopen(PW_SYNC_PERF_FILE,"wb");assert(control);
 fprintf(control,"version=1\natomic_lock=%u\ndefer_signals=%u\npe_fast_sync=%u\n",!!(configured&1),!!(configured&2),!!(configured&4));fclose(control);
 pw_sync_perf_configure();assert(pw_sync_perf_flags()==mode);
 if(getenv("TEST_PE_LANES"))pw_parallel_settings=1;
 control=fopen(PW_SYNC_PERF_FILE,"wb");assert(control);fputs("version=1\natomic_lock=1\ndefer_signals=1\npe_fast_sync=1\n",control);fclose(control);
 pw_sync_perf_configure();assert(pw_sync_perf_flags()==mode); /* immutable until restart */
 struct sigaction sa={0};sa.sa_handler=handler;sigemptyset(&sa.sa_mask);assert(!sigaction(SIGUSR1,&sa,NULL));assert(!sigaction(SIGQUIT,&sa,NULL));
 pw_ntsync_lock();pw_ntsync_lock();assert(!pthread_kill(pthread_self(),SIGUSR1));assert(!delivered);
 assert(deferred==((mode&2)?1:0));pw_ntsync_unlock();assert(!delivered);pw_ntsync_unlock();assert(delivered==1&&!pw_sync_guard);
 assert(!pw_sync_perf_defer(2));
 pthread_t t[4];for(unsigned i=0;i<4;i++)assert(!pthread_create(&t[i],NULL,worker,NULL));
 for(unsigned i=0;i<4;i++)assert(!pthread_join(t[i],NULL));assert(total==80000&&!pw_lock_depth&&!pw_sync_guard);
 if(mode!=7) {assert(!pw_sync_pe_context());printf("PASS mode=%u: parsing, dependency rejection, recursive signals and 80,000 contended updates\n",mode);return 0;}
 assert(pw_sync_pe_context()==&pw_pe_context&&pw_pe_context.size==80);
 int e=event(1,1),a=event(0,1),s=semaphore(2,3),m=mutex();assert(e>=0&&a>=0&&s>=0&&m>=0);
 bind(4,e);bind(8,a);bind(12,s);bind(16,m);
 struct pw_pe_sync_request r;unsigned hs[2]={4,8};
 if(pw_parallel_settings){
  unsigned first,second;assert(pw_parallel_read_try((unsigned)e,(unsigned)e,&first,&second));
  r=(struct pw_pe_sync_request){.op=PW_PE_WAIT,.count=1,.owner=42,.handles={4}};
  assert(!pw_pe_sync_leaf(&pw_pe_context,&r)&&!pw_sync_guard&&pw_parallel_gate==1);
  pw_parallel_read_leave(first,second,0);
 }

 assert(call(PW_PE_WAIT,2,hs,0,42,0,&r)&&r.status==0);
 hs[0]=8;assert(call(PW_PE_WAIT,1,hs,0,42,0,&r)&&!pw_get(a)->signaled);
 assert(!call(PW_PE_WAIT,1,hs,0,42,0,&r)); /* would block */
 assert(call(PW_PE_EVENT_SET,1,hs,0,42,0,&r)&&pw_get(a)->signaled);
 assert(call(PW_PE_EVENT_RESET,1,hs,0,42,0,&r)&&!pw_get(a)->signaled);
 hs[0]=4;hs[1]=12;assert(call(PW_PE_WAIT,2,hs,1,42,0,&r)&&pw_get(s)->count==1);
 hs[1]=8;assert(!call(PW_PE_WAIT,2,hs,1,42,0,&r)&&pw_get(e)->signaled); /* all-or-nothing */
 hs[1]=4;assert(!call(PW_PE_WAIT,2,hs,1,42,0,&r)); /* duplicate fallback */
 hs[0]=16;assert(call(PW_PE_WAIT,1,hs,0,42,0,&r));assert(call(PW_PE_WAIT,1,hs,0,42,0,&r)&&pw_get(m)->count==2);
 assert(!call(PW_PE_MUTEX_RELEASE,1,hs,0,43,0,&r)&&pw_get(m)->count==2);
 assert(call(PW_PE_MUTEX_RELEASE,1,hs,0,42,0,&r)&&pw_get(m)->count==1);
 assert(call(PW_PE_MUTEX_RELEASE,1,hs,0,42,0,&r)&&!pw_get(m)->count);
 pw_get(m)->ownerdead=1;assert(!call(PW_PE_WAIT,1,hs,0,42,0,&r));pw_get(m)->ownerdead=0;
 hs[0]=12;assert(!call(PW_PE_SEM_RELEASE,1,hs,0,42,3,&r)&&pw_get(s)->count==1);
 assert(call(PW_PE_SEM_RELEASE,1,hs,0,42,2,&r)&&pw_get(s)->count==3);
 hs[0]=4;pw_get(e)->server_waiters=1;assert(!call(PW_PE_WAIT,1,hs,0,42,0,&r));pw_get(e)->server_waiters=0;
 pw_get(e)->waiters.next=(void *)1;assert(!call(PW_PE_EVENT_SET,1,hs,0,42,0,&r));pw_get(e)->waiters.next=&pw_get(e)->waiters;
 block[1].access=0;assert(!call(PW_PE_WAIT,1,hs,0,42,0,&r));block[1].access=0xffffffffu;
 hs[0]=100;assert(!call(PW_PE_WAIT,1,hs,0,42,0,&r)); /* cache miss */
 hs[0]=4;pw_sync_atomic_enter(4);r=(struct pw_pe_sync_request){.op=PW_PE_WAIT,.count=1,.owner=42,.handles={4}};
 assert(!pw_pe_sync_leaf(&pw_pe_context,&r)&&pw_sync_guard==4);pw_sync_atomic_leave();
 /* A close racing a borrowed cache ref cannot recycle it before the leaf drops it. */
 r=(struct pw_pe_sync_request){0};pw_ntsync_lock();struct inproc_sync *c=pw_pe_cache_get(4,&r);assert(c&&c->refcount==2);
 __atomic_store_n(&c->closed,1,__ATOMIC_RELEASE);assert(__atomic_sub_fetch(&c->refcount,1,__ATOMIC_RELEASE)==1);
 pw_pe_cache_put(c,&r);assert(c->refcount==0&&r.cleanup_count==1&&r.cleanup[0]==(unsigned)e);pw_ntsync_unlock();
 assert(pw_sync_pe_cleanup(&r));assert(pw_ntsync_close(e)==0);
 int replacement=event(1,0);bind(4,replacement);assert(!call(PW_PE_WAIT,1,hs,0,42,0,&r));
 assert(call(PW_PE_EVENT_SET,1,hs,0,42,0,&r)&&pw_get(replacement)->signaled);
 for(unsigned i=0;i<4;i++)assert(!pthread_create(&t[i],NULL,mixed_worker,(void *)(uintptr_t)i));
 for(unsigned i=0;i<4;i++)assert(!pthread_join(t[i],NULL));assert(mixed_value==20000&&!pw_get(m)->count);
 for(unsigned h=4;h<=16;h+=4) {struct inproc_sync *c=&block[h/4];int id=c->fd;c->closed=1;assert(__atomic_sub_fetch(&c->refcount,1,__ATOMIC_RELEASE)==0);assert(!pw_ntsync_close(id));assert(!pw_ntsync_close(id));}
 assert(!pw_live&&!pw_sync_guard);
 printf("PASS mode=7: PE hit/fallback, wait-any/all, rights, recursion, ownership, abandon/overflow/waiter fallback, close and handle/ID reuse; hits=%llu\n",(unsigned long long)pw_pe_context.hits);
}
'''

with tempfile.TemporaryDirectory() as directory:
    p = Path(directory)
    (p/'test.c').write_text(SOURCE)
    subprocess.run(['cc', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-Wno-misleading-indentation', '-fsanitize='+('thread' if '--tsan' in sys.argv else 'address,undefined'), '-fno-omit-frame-pointer',
                    '-DPW_SYNC_PERF_FILE="'+str(p/'flags.txt')+'"', '-I'+str(ROOT/'platform/ps4'), str(p/'test.c'), '-pthread', '-o', str(p/'test')], check=True)
    command=(['setarch','x86_64','-R'] if '--tsan' in sys.argv else [])+[str(p/'test')]
    for mode in (0, 1, 3, 7):
        subprocess.run([*command, str(mode)], check=True, timeout=90)
    if '--lanes' in sys.argv:
        import os
        subprocess.run([*command,'7'],check=True,timeout=90,env=dict(os.environ,TEST_PE_LANES='1'))
    for invalid in (2, 4, 5, 6):
        subprocess.run([*command, '0', str(invalid)], check=True, timeout=90)
