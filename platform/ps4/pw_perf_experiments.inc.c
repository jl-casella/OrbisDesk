/* SPDX-License-Identifier: MIT */
/* Linked once through wine_vk_runtime.c, shared by RADV/Crema and the title's sink. */
#include "pw_perf_experiments.h"
#include <stdlib.h>
#include <errno.h>
static pthread_once_t exp_once=PTHREAD_ONCE_INIT;
static unsigned exp_flags;
static int exp_trace,exp_limit_value=-1,exp_fg_value=-1;
static const char *exp_run="none";
static uint64_t exp_counts[PW_EXP_METRICS],exp_work[PW_EXP_METRICS],exp_ns[PW_EXP_METRICS],exp_max[PW_EXP_METRICS];
static pthread_mutex_t exp_report_lock=PTHREAD_MUTEX_INITIALIZER;
static uint64_t exp_start,exp_frames;
static const char *const exp_names[]={"submit","gnm","queue","wait","copy","regions","update","alloc","onion","barrier","pipe","pipe_part"};
#ifndef PW_EXP_SOURCE_REV
#define PW_EXP_SOURCE_REV "unrecorded"
#define PW_EXP_CODE_HASH "unrecorded"
#endif
static void exp_init(void)
{
    const char *s=getenv("ORBIS_PERF_FLAGS");
    if(s&&*s) {unsigned n=0;for(const char *p=s;*p;p++) {if(*p<'0'||*p>'9'||n>PW_EXP_ALL) {n=0;break;} n=n*10+*p-'0';} if(n<=PW_EXP_ALL)exp_flags=n;}
    s=getenv("ORBIS_PERF_TRACE");exp_trace=s&&!strcmp(s,"1");
    s=getenv("ORBIS_PERF_LIMIT");if(s) {if(!strcmp(s,"0"))exp_limit_value=0;else if(!strcmp(s,"30"))exp_limit_value=30;else if(!strcmp(s,"60"))exp_limit_value=60;}
    s=getenv("ORBIS_PERF_FG");if(s&&(!strcmp(s,"0")||!strcmp(s,"1")))exp_fg_value=s[0]-'0';
    s=getenv("ORBIS_PERF_RUN");if(s&&*s)exp_run=s; /* environment frozen before device creation */
    fprintf(stderr,"PWEXPBACKEND version=1 run=%s flags=%u trace=%d source_rev=%s code_hash=%s\n",exp_run,exp_flags,exp_trace,PW_EXP_SOURCE_REV,PW_EXP_CODE_HASH);
}
static void exp_ready(void) {pw_vk_pthread_once(&exp_once,exp_init);}
int pw_exp_enabled(unsigned flag) {exp_ready();return !!(exp_flags&flag);}
int pw_exp_limit(int fallback) {exp_ready();return exp_limit_value<0?fallback:exp_limit_value;}
int pw_exp_fg(int fallback) {exp_ready();return exp_fg_value<0?fallback:exp_fg_value;}
uint64_t pw_exp_clock(void) {exp_ready();return exp_trace?sceKernelGetProcessTime()*1000:0;}
void pw_exp_event(unsigned kind,uint64_t work,uint64_t ns)
{
    exp_ready();if(!exp_trace||kind>=PW_EXP_METRICS)return;
    __atomic_fetch_add(&exp_counts[kind],1,__ATOMIC_RELAXED);
    __atomic_fetch_add(&exp_work[kind],work,__ATOMIC_RELAXED);
    __atomic_fetch_add(&exp_ns[kind],ns,__ATOMIC_RELAXED);
    uint64_t old=__atomic_load_n(&exp_max[kind],__ATOMIC_RELAXED);
    while(old<ns&&!__atomic_compare_exchange_n(&exp_max[kind],&old,ns,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
}
static void exp_report(uint64_t now,const char *reason)
{
    fprintf(stderr,"PWEXPWINDOW version=1 run=%s flags=%u end_us=%llu window_us=%llu frames=%llu reason=%s cumulative=1\n",exp_run,exp_flags,
        (unsigned long long)now,(unsigned long long)(exp_start&&now>=exp_start?now-exp_start:0),(unsigned long long)exp_frames,reason);
    for(unsigned k=0;k<PW_EXP_METRICS;k++) fprintf(stderr,"PWEXPWORK version=1 run=%s flags=%u end_us=%llu kind=%s count=%llu work=%llu ns=%llu max_ns=%llu\n",exp_run,exp_flags,(unsigned long long)now,exp_names[k],
        (unsigned long long)__atomic_load_n(&exp_counts[k],__ATOMIC_RELAXED),(unsigned long long)__atomic_load_n(&exp_work[k],__ATOMIC_RELAXED),
        (unsigned long long)__atomic_load_n(&exp_ns[k],__ATOMIC_RELAXED),(unsigned long long)__atomic_load_n(&exp_max[k],__ATOMIC_RELAXED));
    exp_start=now;
}
void pw_exp_frame(void)
{
    int saved=errno;exp_ready();if(!exp_trace){errno=saved;return;}
    uint64_t now=sceKernelGetProcessTime();
    pthread_mutex_lock(&exp_report_lock);exp_frames++;
    if(!exp_start)exp_start=now;
    if(now>=exp_start&&now-exp_start>=5000000)exp_report(now,"present");
    pthread_mutex_unlock(&exp_report_lock);errno=saved;
}
void pw_exp_flush(const char *reason)
{
    int saved=errno;exp_ready();if(!exp_trace){errno=saved;return;}
    pthread_mutex_lock(&exp_report_lock);exp_report(sceKernelGetProcessTime(),reason);pthread_mutex_unlock(&exp_report_lock);errno=saved;
}
