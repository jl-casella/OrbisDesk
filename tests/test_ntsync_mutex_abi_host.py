#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Real ntsync initializer with SDK declarations and kernel-sized attribute writes."""
from pathlib import Path
import subprocess,tempfile

ROOT=Path(__file__).resolve().parents[1]
source=(ROOT/'platform/ps4/pw_ntsync.inc.c').read_text()
start=source.index('static void pw_lock_init( void )')
end=source.index('\n}\n',start)+3
initializer=source[start:end]
prefix=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef int pthread_mutexattr_t;
typedef void *pthread_mutex_t;
#define PTHREAD_MUTEX_RECURSIVE 2
static pthread_mutex_t pw_lock;
static unsigned calls;
static const uintptr_t handle=0x1234567887654321ull;
static __attribute__((noinline)) int pthread_mutexattr_init(pthread_mutexattr_t *p){memcpy(p,&handle,8);calls++;return 0;}
static __attribute__((noinline)) int pthread_mutexattr_settype(pthread_mutexattr_t *p,int type){uintptr_t v;memcpy(&v,p,8);assert(v==handle&&type==2);calls++;return 0;}
static __attribute__((noinline)) int pthread_mutex_init(pthread_mutex_t *p,const pthread_mutexattr_t *a){uintptr_t v;memcpy(&v,a,8);assert(v==handle);*p=(void *)handle;calls++;return 0;}
static __attribute__((noinline)) int pthread_mutexattr_destroy(pthread_mutexattr_t *p){uintptr_t zero=0;memcpy(p,&zero,8);calls++;return 0;}
'''
suffix=r'''
int main(void){for(unsigned i=0;i<10000;i++)pw_lock_init();assert(calls==40000&&pw_lock==(void *)handle);puts("PASS: actual ntsync initializer with four-byte SDK attributes and eight-byte kernel init/read/destroy");}
'''
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name);c=tmp/'check.c';exe=tmp/'check'
    command=['cc','-D__ORBIS__','-std=c11','-g','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer',str(c),'-o',str(exe)]
    # Keep the actual initializer and deliberately shrink only its backing
    # storage to the SDK declaration. The sanitizer must detect the old bug.
    declaration='union { pthread_mutexattr_t sdk; void *kernel_handle; } storage = {0};'
    assert initializer.count(declaration)==1
    unsafe=initializer.replace(declaration,'pthread_mutexattr_t storage = 0;').replace('&storage.sdk','&storage')
    c.write_text(prefix+unsafe+suffix)
    subprocess.run(command,check=True)
    negative=subprocess.run([str(exe)],capture_output=True,text=True)
    assert negative.returncode and 'stack-buffer-overflow' in negative.stderr,negative.stderr
    print('PASS: negative control reproduces stack-buffer-overflow with SDK-sized storage')
    c.write_text(prefix+initializer+suffix)
    subprocess.run(command,check=True)
    subprocess.run([str(exe)],check=True)
