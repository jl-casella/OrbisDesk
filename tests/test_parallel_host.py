#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check real lane overlap, exclusive lifetime barrier and signal redelivery."""
import subprocess,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CODE=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include "pw_ntsync.inc.c"
static unsigned phase;static int id;static volatile sig_atomic_t delivered,deferred;
static void handler(int s){if(pw_sync_perf_defer(s==SIGQUIT?1:2))deferred++;else delivered++;}
static void *writer(void *unused){(void)unused;__atomic_store_n(&phase,1,__ATOMIC_RELEASE);pw_ntsync_lock();__atomic_store_n(&phase,2,__ATOMIC_RELEASE);assert(pw_get(id));pw_ntsync_unlock();return NULL;}
static void *reader(void *unused){(void)unused;unsigned a,b;assert(pw_parallel_read_try(2,2,&a,&b));__atomic_store_n(&phase,3,__ATOMIC_RELEASE);while(__atomic_load_n(&phase,__ATOMIC_ACQUIRE)==3)sched_yield();pw_parallel_read_leave(a,b,1);return NULL;}
int main(void){
 unsigned v;const char *valid="version=1\nobject_lanes=1\ncs_wake=1\n";assert(pw_parallel_parse(valid,strlen(valid),&v)&&v==3);
 const char *bad[]={"version=1\nobject_lanes=1\n","version=2\nobject_lanes=1\ncs_wake=0\n","version=1\nobject_lanes=1\ncs_wake=0\ncs_wake=1\n","version=1\nobject_lanes=2\ncs_wake=0\n"};
 for(unsigned i=0;i<4;i++)assert(!pw_parallel_parse(bad[i],strlen(bad[i]),&v));
 assert(!pw_parallel_parse(valid,strlen(valid)+1,&v));
 for(unsigned cpu=0;cpu<8;cpu++)for(unsigned mask=0;mask<4;mask++){
   FILE *f=fopen(PW_PARALLEL_FILE,"w");assert(f);fprintf(f,"version=1\nobject_lanes=%u\ncs_wake=%u\n",!!(mask&1),!!(mask&2));fclose(f);
   pw_sync_flags=cpu;pw_parallel_configured=0;pw_parallel_configure();assert(pw_parallel_flags()==((mask&1)&&cpu!=3&&cpu!=7?0:mask));
 }
 pw_sync_flags=3;pw_parallel_settings=1;struct ntsync_event_args e={1,1};id=pw_ntsync_ioctl_server(PW_NTSYNC_DEVICE_ID,NTSYNC_IOC_CREATE_EVENT,&e);assert(id>0);
 unsigned a,b;assert(pw_parallel_read_try(1,1,&a,&b));pthread_t t;assert(!pthread_create(&t,NULL,reader,NULL));while(__atomic_load_n(&phase,__ATOMIC_ACQUIRE)!=3)sched_yield();
 unsigned c,d;assert(!pw_parallel_read_try(2,2,&c,&d)); /* busy stripe must not wait */
 __atomic_store_n(&phase,4,__ATOMIC_RELEASE);pthread_join(t,NULL);pw_parallel_read_leave(a,b,1);
 phase=0;assert(pw_parallel_read_try(1,1,&a,&b));assert(!pthread_create(&t,NULL,writer,NULL));while(__atomic_load_n(&pw_parallel_gate,__ATOMIC_ACQUIRE)!=0x80000001u)sched_yield();
 assert(phase==1);assert(!pw_parallel_read_try(3,3,&c,&d));pw_parallel_read_leave(a,b,1);pthread_join(t,NULL);assert(phase==2&&!pw_parallel_gate);
 struct sigaction sa={.sa_handler=handler};sigemptyset(&sa.sa_mask);sigaction(SIGUSR1,&sa,NULL);sigaction(SIGQUIT,&sa,NULL);
 assert(pw_parallel_read_try(1,1,&a,&b));raise(SIGUSR1);raise(SIGQUIT);assert(deferred==2&&!delivered);pw_parallel_read_leave(a,b,1);assert(delivered==2);
 assert(pw_ntsync_close(id)==0);puts("PASS: configuration matrix, overlapping stripes, try-only contention, writer lifetime exclusion, deferred suspend/quit");
}
'''
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name);src=tmp/'check.c';src.write_text(CODE);exe=tmp/'check'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-Wall','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer','-DPW_PARALLEL_FILE="'+str(tmp/'control')+'"','-I'+str(ROOT/'platform/ps4'),str(src),'-lpthread','-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
