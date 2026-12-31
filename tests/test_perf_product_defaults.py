#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Actual product startup policy: defaults, explicit overrides, quiet mode and rejection."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[1]
CODE=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>
#include "pw_ntsync.inc.c"
#include "hw_perf_experiments.h"
static void put(const char *path,const char *text){FILE *f=fopen(path,"w");assert(f);assert(fputs(text,f)>=0);assert(!fclose(f));}
static void boot(void){pw_sync_configured=pw_parallel_configured=0;pw_sync_perf_configure();pw_parallel_configure();}
int main(void){
 struct hw_perf_experiments g=hw_perf_experiments_load();assert(g.active&&g.flags==63&&!g.trace&&g.vk_batch_run&&g.vk_batch_stage&&g.fast_qpc&&g.limit==-1&&g.fg==-1);hw_perf_experiments_export(&g);
 boot();assert(pw_sync_perf_flags()==7&&pw_parallel_flags()==3&&!pw_parallel_trace);
 unsigned a,b;assert(pw_parallel_read_try(1,1,&a,&b));pw_parallel_read_leave(a,b,1);assert(!pw_parallel_hits&&!pw_parallel_misses);
 put(HW_PERF_EXPERIMENTS_FILE,"copy_coalesce=0\ntrace=0\n");g=hw_perf_experiments_load();assert(g.flags==61&&!g.trace); /* omitted paths retain defaults */
 put(HW_PERF_EXPERIMENTS_FILE,"submit_batch=0\ncopy_coalesce=0\nstream_updates=0\nupload_onion=0\nwait_spin=0\nraster_8rb=0\ntrace=0\n");g=hw_perf_experiments_load();assert(g.flags==0&&!g.trace);
 put(PW_SYNC_PERF_FILE,"version=1\natomic_lock=0\ndefer_signals=0\npe_fast_sync=0\n");put(PW_PARALLEL_FILE,"version=1\nobject_lanes=0\ncs_wake=0\n");boot();assert(!pw_sync_perf_flags()&&!pw_parallel_flags());
 put(PW_SYNC_PERF_FILE,"version=1\natomic_lock=1\ndefer_signals=1\npe_fast_sync=1\n");put(PW_PARALLEL_FILE,"version=1\nobject_lanes=1\ncs_wake=1\n");boot();assert(pw_sync_perf_flags()==7&&pw_parallel_flags()==3); /* explicit PE and lanes share lifetime gate */
 put(PW_SYNC_PERF_FILE,"version=1\natomic_lock=1\ndefer_signals=1\npe_fast_sync=0\n");boot();assert(pw_sync_perf_flags()==3&&pw_parallel_flags()==3);
 put(PW_SYNC_PERF_FILE,"version=1\natomic_lock=1\ndefer_signals=1\npe_fast_sync=1\n");
 put(PW_PARALLEL_FILE,"version=1\nobject_lanes=0\ncs_wake=1\n");boot();assert(pw_sync_perf_flags()==7&&pw_parallel_flags()==2);
 put(HW_PERF_EXPERIMENTS_FILE,"trace=1\ntrace=0\n");g=hw_perf_experiments_load();assert(!g.flags&&!g.trace&&!g.active&&!g.vk_batch_run&&!g.vk_batch_stage&&!g.fast_qpc);
 put(PW_SYNC_PERF_FILE,"invalid\n");put(PW_PARALLEL_FILE,"invalid\n");boot();assert(!pw_sync_perf_flags()&&!pw_parallel_flags());
 assert(!unlink(PW_SYNC_PERF_FILE)&&!unlink(PW_PARALLEL_FILE));put(HW_PERF_EXPERIMENTS_FILE,"trace=1\n");g=hw_perf_experiments_load();assert(g.flags==63&&g.trace);hw_perf_experiments_export(&g);boot();assert(pw_parallel_trace);
 assert(pw_parallel_read_try(1,1,&a,&b));pw_parallel_read_leave(a,b,1);assert(pw_parallel_hits==1);
 puts("PASS: product GPU63 CPU7 parallel3, PE on, diagnostics off, user overrides, invalid config rejection, explicit trace opt-in");
}
'''
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name);src=tmp/'check.c';src.write_text(CODE);exe=tmp/'check'
    macros=[f'-D{k}="{tmp/n}"' for k,n in [('HW_PERF_EXPERIMENTS_FILE','gpu'),('PW_SYNC_PERF_FILE','cpu'),('PW_PARALLEL_FILE','parallel')]]
    subprocess.run(['cc','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-misleading-indentation','-fsanitize=address,undefined','-fno-omit-frame-pointer',*macros,'-I'+str(ROOT/'platform/ps4'),'-I'+str(ROOT/'native'),str(src),'-pthread','-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
