#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the real Wine once adapter with the SDK's four-byte ABI and adjacent live data."""
from pathlib import Path
import subprocess,tempfile

ROOT=Path(__file__).resolve().parents[1]
CHECK=r'''
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
extern int pw_wine_pthread_once(uint32_t *,void (*)(void));
static struct {uint32_t before,once;uint64_t mutex_handle,after;} state={0x12345678,0,0xfedcba9876543210ull,0xaabbccddeeff0011ull};
static unsigned initializations;
static void init(void){__atomic_add_fetch(&initializations,1,__ATOMIC_SEQ_CST);}
static void *worker(void *arg){(void)arg;for(unsigned i=0;i<10000;i++)assert(!pw_wine_pthread_once(&state.once,init));return NULL;}
int main(void){
 pthread_t threads[8];
 for(unsigned i=0;i<8;i++)assert(!pthread_create(&threads[i],NULL,worker,NULL));
 for(unsigned i=0;i<8;i++)assert(!pthread_join(threads[i],NULL));
 assert(initializations==1&&state.once==2&&state.before==0x12345678);
 assert(state.mutex_handle==0xfedcba9876543210ull&&state.after==0xaabbccddeeff0011ull);
 puts("PASS: real four-byte once adapter, 80,000 concurrent calls, one initializer and intact adjacent mutex handle");
}
'''
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name);shim=tmp/'sdk';shim.mkdir()
    (shim/'pthread.h').write_text('typedef unsigned int pthread_once_t;\n#define PTHREAD_ONCE_INIT 0\n')
    (tmp/'check.c').write_text(CHECK)
    common=['cc','-std=c11','-g','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer']
    subprocess.run([*common,'-I'+str(shim),'-c',str(ROOT/'platform/ps4/pw_wine_once.c'),'-o',str(tmp/'once.o')],check=True)
    subprocess.run([*common,'-pthread',str(tmp/'check.c'),str(tmp/'once.o'),'-o',str(tmp/'check')],check=True)
    subprocess.run([str(tmp/'check')],check=True)
