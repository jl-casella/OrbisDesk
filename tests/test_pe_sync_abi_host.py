#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the actual PE helper with Microsoft ABI against the native SysV leaf.

Only environment/TEB/private-query plumbing is a host shim. Object operations,
request layout and the cross-ABI function-pointer call use production sources.
This is not a PS4 or Wine runtime acceptance test.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
NATIVE = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include "pw_ntsync.inc.c"
typedef void *HANDLE;typedef int32_t LONG;
#define SYNCHRONIZE 0x100000u
#define EVENT_MODIFY_STATE 2u
#define MUTANT_QUERY_STATE 1u
#define SEMAPHORE_MODIFY_STATE 2u
#define INPROC_SYNC_CACHE_ENTRIES 1
#define INPROC_SYNC_CACHE_BLOCK_SIZE 8
struct inproc_sync {LONG refcount;int fd;unsigned access;unsigned short type,closed;};
static struct inproc_sync cache[8];static struct inproc_sync *inproc_sync_cache[1]={cache};
static int inproc_device_fd=PW_NTSYNC_DEVICE_ID;
static unsigned inproc_sync_handle_to_index(HANDLE h,unsigned *entry){*entry=(unsigned)(uintptr_t)h/32;return ((unsigned)(uintptr_t)h/4)%8;}
int pthread_getthreadid_np(void){return (int)syscall(SYS_gettid);}
#include "pw_pe_sync_native.inc.c"
void *host_context(void){return pw_sync_pe_context();}
int host_cleanup(void *r){return pw_sync_pe_cleanup(r);}
void host_fail(void){abort();}
extern __attribute__((ms_abi)) int guest_check(void);
int main(void){
 pw_sync_flags=7;pw_sync_configured=1;pw_parallel_settings=getenv("TEST_PE_LANES")?1:0;struct ntsync_event_args args={1,1};
 int id=pw_ntsync_ioctl_server(PW_NTSYNC_DEVICE_ID,NTSYNC_IOC_CREATE_EVENT,&args);assert(id>=0);
 assert(pw_ntsync_dup(id)==id);cache[1]=(struct inproc_sync){.refcount=1,.fd=id,.access=0xffffffffu};
 assert(guest_check()==1);assert(pw_pe_context.hits==3&&pw_pe_context.fallbacks==1);
 assert(pw_get(id)->signaled&&cache[1].refcount==1&&!pw_sync_guard);
 assert(!pw_ntsync_close(id)&&!pw_ntsync_close(id)&&!pw_live);
 puts("PASS: Microsoft-ABI PE helper calls real SysV native leaf; shared layout, private context and event state transitions verified");
}
'''
GUEST = r'''
#include <stdint.h>
#include <stddef.h>
typedef uint16_t WCHAR;typedef int32_t LONG,NTSTATUS,THREADINFOCLASS;typedef int BOOL;
typedef uint32_t ULONG;typedef uintptr_t ULONG_PTR;typedef intptr_t LONG_PTR;typedef void *HANDLE;
typedef struct {uint16_t Length,MaximumLength;WCHAR *Buffer;} UNICODE_STRING;
#define TRUE 1
#define FALSE 0
#define HandleToULong(p) ((ULONG)(uintptr_t)(p))
struct teb {void *TlsSlots[64];struct {void *UniqueThread;} ClientId;};
static struct teb teb={.ClientId={.UniqueThread=(void *)42}};
static struct teb *NtCurrentTeb(void){return &teb;}
extern __attribute__((sysv_abi)) void *host_context(void);
extern __attribute__((sysv_abi)) int host_cleanup(void *);
extern __attribute__((sysv_abi,noreturn)) void host_fail(void);
static void RtlInitUnicodeString(UNICODE_STRING *s,const WCHAR *p){s->Buffer=(WCHAR *)p;s->Length=0;while(*p++){s->Length+=2;}s->MaximumLength=s->Length+2;}
static NTSTATUS RtlQueryEnvironmentVariable_U(void *env,const UNICODE_STRING *key,UNICODE_STRING *out){(void)env;(void)key;out->Buffer[0]='7';out->Length=2;return 0;}
#include "pw_sync_perf.h"
static NTSTATUS NtQueryInformationThread(HANDLE handle,THREADINFOCLASS kind,void *out,ULONG bytes,ULONG *returned){
 (void)handle;(void)returned;
 if((uint32_t)kind==PW_SYNC_INFO_CLASS&&bytes==sizeof(void *)){*(void **)out=host_context();return 0;}
 if((uint32_t)kind==PW_SYNC_CLEAN_CLASS&&bytes==sizeof(struct pw_pe_sync_request))return host_cleanup(out)?0:(NTSTATUS)0xc000000d;
 return (NTSTATUS)0xc0000003;
}
static void RtlRaiseStatus(NTSTATUS status){(void)status;host_fail();}
#include "pw_pe_sync_guest.inc.c"
int guest_check(void){
 HANDLE h=(HANDLE)4;NTSTATUS status=-1;
 if(!pw_pe_sync_try(PW_PE_WAIT,1,&h,0,0,&status)||status)return 0;
 if(!pw_pe_sync_try(PW_PE_EVENT_RESET,1,&h,0,0,&status)||status)return 0;
 if(pw_pe_sync_try(PW_PE_WAIT,1,&h,0,0,&status))return 0;
 if(!pw_pe_sync_try(PW_PE_EVENT_SET,1,&h,0,0,&status)||status)return 0;
 return 1;
}
'''

with tempfile.TemporaryDirectory() as directory:
    p = Path(directory)
    (p/'native.c').write_text(NATIVE)
    (p/'guest.c').write_text(GUEST)
    common = ['cc', '-std=gnu11', '-O2', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-misleading-indentation', '-I'+str(ROOT/'platform/ps4')]
    subprocess.run([*common, '-mabi=ms', '-fshort-wchar', '-fno-builtin', '-fno-stack-protector',
                    '-c', str(p/'guest.c'), '-o', str(p/'guest.o')], check=True)
    subprocess.run([*common, '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    str(p/'native.c'), str(p/'guest.o'), '-pthread', '-o', str(p/'check')], check=True)
    subprocess.run([str(p/'check')], check=True)
    import os
    subprocess.run([str(p/'check')],check=True,env=dict(os.environ,TEST_PE_LANES="1"))
