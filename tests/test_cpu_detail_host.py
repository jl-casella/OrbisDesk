#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise actual diagnostic counters and ntsync lock/unlock under sanitizers."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

if 'pw_cpu_diag.inc.c' not in (ROOT/'platform/ps4/pw_optrace.inc.c').read_text():
    # The CPU detail recorder needs #426's operation trace, which is out while it stops the Rockstar
    # Social Club sign-in (pw_ntsync.inc.c). This test returns with it.
    print('SKIP: CPU detail recorder not in the operation trace')
    raise SystemExit(0)


def function(text, name):
    at = text.index(name+'( void )')
    start = text.rfind('\n', 0, at)+1
    end = text.index('\n}\n', at)+3
    return text[start:end]


SOURCE = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <signal.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static __thread uint64_t fake_clock=100,clock_reads;
static uint64_t clock_tick(void) {clock_reads++;return fake_clock+=100;}
#define PW_OPTRACE_READ_TSC() clock_tick()
uint64_t sceKernelGetProcessTime(void) {return fake_clock/1000;}
int pthread_getthreadid_np(void) {return 7;}
static void pw_cpu_diag_identity(unsigned tid) {(void)tid;}
#include "pw_optrace.inc.c"
static pthread_mutex_t pw_lock;
static pthread_once_t pw_lock_once=PTHREAD_ONCE_INIT;
static unsigned pw_lock_depth;
static pthread_t pw_lock_owner;
static sigset_t pw_lock_saved_mask;
#include "pw_sync_perf.inc.c"
#include "pw_parallel_perf.inc.c"
#define PW_LOCK_SIGMASK pthread_sigmask
#define PW_NTSYNC_ONCE pthread_once
#define PW_CPU_DIAG(call) do {if(pw_cpu_diag_enabled()) call;} while(0)
'''

SUFFIX = r'''
static void *worker(void *unused) {
 (void)unused;
 assert(!pw_cpu_locks.calls);
 pw_ntsync_lock();pw_ntsync_unlock();
 assert(pw_cpu_locks.calls==1&&pw_cpu_locks.samples==1&&!pw_cpu_locks.depth);
 return NULL;
}
int main(void) {
 pw_optrace_configure(1000000000,1);
 __atomic_store_n(&pw_cpu_detail,0,__ATOMIC_RELEASE);
 const char *bad[]={"","0","1\n\n","1x","1\r"," 1","1\0x"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!pw_cpu_detail_parse(bad[i],i==6?3:strlen(bad[i])));
 assert(pw_cpu_detail_parse("1",1)&&pw_cpu_detail_parse("1\n",2)&&pw_cpu_detail_parse("1\r\n",3));
 pw_ntsync_lock();pw_ntsync_unlock();
 assert(!clock_reads&&!pw_cpu_locks.calls);
 struct pw_opstamp off={.active=1};int64_t timeout=-10000;
 pw_cpu_diag_wait_prepare(&off,0x123,1,&timeout,0x1000);assert(!off.detail);
 __atomic_store_n(&pw_cpu_detail,1,__ATOMIC_RELEASE);
 for(unsigned i=0;i<100;i++) {
  pw_ntsync_lock();pw_ntsync_lock();assert(pw_lock_depth==2);
  pw_ntsync_unlock();pw_ntsync_unlock();
 }
 assert(!pw_lock_depth&&!pw_cpu_locks.depth);
 assert(pw_cpu_locks.calls==200&&pw_cpu_locks.nested==100&&pw_cpu_locks.samples==2);
 assert(pw_cpu_locks.mask==200&&pw_cpu_locks.once==200&&pw_cpu_locks.wait==200&&pw_cpu_locks.hold==200&&pw_cpu_locks.unmask==200);
 pthread_t thread;assert(!pthread_create(&thread,NULL,worker,NULL));assert(!pthread_join(thread,NULL));
 assert(pw_cpu_locks.calls==200&&pw_cpu_locks.samples==2); /* thread-local coverage */
 for(unsigned i=0;i<100000;i++) {
  struct pw_opstamp s={.active=1,.tsc=100};
  pw_cpu_diag_wait_prepare(&s,0x123,3,&timeout,0x1000);
  pw_cpu_diag_wait_end(s,PW_OP_WAIT_MANY,0x102,1000);
 }
 assert(pw_cpu_waits.op[PW_OP_WAIT_MANY].calls==100000);
 assert(pw_cpu_waits.op[PW_OP_WAIT_MANY].relative==100000&&pw_cpu_waits.op[PW_OP_WAIT_MANY].timeout==100000);
 assert(pw_cpu_waits.samples==8&&pw_cpu_waits.sample[0].handle==0x123&&pw_cpu_waits.sample[0].count==3);
 int64_t values[]={0,55};
 for(unsigned i=0;i<3;i++) {
  struct pw_opstamp s={.active=1,.tsc=100};
  pw_cpu_diag_wait_prepare(&s,0x321,1,i<2?&values[i]:NULL,0x2000);
  pw_cpu_diag_wait_end(s,PW_OP_WAIT_ONE,i==2?0xc0:0,100);
 }
 assert(pw_cpu_waits.op[PW_OP_WAIT_ONE].zero==1&&pw_cpu_waits.op[PW_OP_WAIT_ONE].absolute==1&&pw_cpu_waits.op[PW_OP_WAIT_ONE].infinite==1);
 assert(pw_cpu_waits.op[PW_OP_WAIT_ONE].success==2&&pw_cpu_waits.op[PW_OP_WAIT_ONE].other==1);
 pw_cpu_locks.sequence=128;
 pw_ntsync_lock();fake_clock=1;pw_ntsync_unlock();
 assert(pw_cpu_locks.invalid==1&&pw_cpu_locks.samples==2);
 fake_clock=6000000000ull;pw_cpu_diag_flush(fake_clock,0x24);
 assert(!pw_cpu_waits.samples&&!pw_cpu_waits.op[PW_OP_WAIT_MANY].calls&&!pw_cpu_locks.calls);
 puts("PASS: strict gate; zero off-mode clock reads; real recursive ntsync lock; TLS independence; sampled phases; wait classification and bounded output");
}
'''

with tempfile.TemporaryDirectory() as directory:
    p = Path(directory)
    text = (ROOT/'platform/ps4/pw_ntsync.inc.c').read_text()
    actual = '\n'.join(function(text, name) for name in ('pw_lock_init', 'pw_ntsync_lock', 'pw_ntsync_unlock'))
    (p/'check.c').write_text(SOURCE+actual+SUFFIX)
    subprocess.run(['cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-function', '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-pthread',
                    '-I'+str(ROOT/'platform/ps4'), str(p/'check.c'), '-o', str(p/'check')], check=True)
    result = subprocess.run([str(p/'check')], check=True, capture_output=True, text=True)
    assert result.stderr.count('PWWAITSAMPLE version=1') == 8
    assert result.stderr.count('PWWAITDIAG version=1') == 2
    assert result.stderr.count('PWLOCKDIAG version=1') == 1
    print(result.stdout.strip())
