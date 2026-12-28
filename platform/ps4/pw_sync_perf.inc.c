/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Included in ntsync, before its lock functions. Configuration is frozen before Wine starts. */
#include "pw_sync_perf.h"
#include "pw_perf_defaults.h"
#include <sched.h>
#include <stdlib.h>
/* The console build does not link the native PE fast sync (pw_ntsync.inc.c), so it is never reported or exported as
 * active there, whatever the control file asks for. Set this back to 1 when tools/build-wine-optrace.py links it again. */
#ifndef PW_SYNC_PE_LINKED
#ifdef __ORBIS__
#define PW_SYNC_PE_LINKED 0
#else
#define PW_SYNC_PE_LINKED 1
#endif
#endif
static unsigned pw_sync_flags,pw_sync_configured;
static int pw_parallel_signal_defer(unsigned bits);
static uint64_t pw_sync_guard;
static int pw_sync_perf_parse(const char *data,size_t size,unsigned *flags)
{
    static const char *const keys[]={"version","atomic_lock","defer_signals","pe_fast_sync"};
    char text[256];unsigned seen=0,value=0;
    if(!size||size>=sizeof(text))return 0;
    for(size_t i=0;i<size;i++)if(!data[i])return 0;
    memcpy(text,data,size);text[size]=0;
    char *p=text;
    while(*p) {
        char *line=p;while(*p&&*p!='\r'&&*p!='\n')p++;
        if(*p)*p++=0;
        if(!*line)continue;
        char *eq=strchr(line,'=');if(!eq)return 0;*eq++=0;
        unsigned k;for(k=0;k<4;k++)if(!strcmp(keys[k],line))break;
        if(k==4||(seen&(1u<<k))||strlen(eq)!=1||(eq[0]!='0'&&eq[0]!='1'))return 0;
        seen|=1u<<k;
        if(!k) {if(eq[0]!='1')return 0;}
        else if(eq[0]=='1')value|=1u<<(k-1);
    }
    if(seen!=15)return 0;
    *flags=value;return 1;
}
static int pw_sync_perf_valid(unsigned flags)
{
    return !(flags&~7u)&&(!(flags&PW_SYNC_DEFER)||(flags&PW_SYNC_ATOMIC))&&(!(flags&PW_SYNC_PE)||flags==7);
}
void pw_sync_perf_configure(void)
{
    if(pw_sync_configured)return;
    char text[256];size_t used=0;int exists=0,failed=0;unsigned requested=PW_DEFAULT_CPU_FLAGS;
#ifdef __ORBIS__
    int fd=sceKernelOpen(PW_SYNC_PERF_FILE,0,0);
    if(fd>=0) {
        exists=1;
        while(used<sizeof(text)) {
            int64_t n=(int64_t)sceKernelRead(fd,text+used,sizeof(text)-used);
            if(n<0||(uint64_t)n>sizeof(text)-used) {failed=1;break;}
            if(!n)break;used+=(size_t)n;
        }
        sceKernelClose(fd);
    } else if(fd!=(int32_t)0x80020002){exists=1;failed=1;}
#else
    FILE *f=fopen(PW_SYNC_PERF_FILE,"rb");
    if(f) {exists=1;used=fread(text,1,sizeof(text),f);failed=ferror(f);fclose(f);}
    else if(errno!=ENOENT){exists=1;failed=1;}
#endif
    int parsed=!exists||(!failed&&pw_sync_perf_parse(text,used,&requested));
    int accepted=parsed&&pw_sync_perf_valid(requested);
    pw_sync_flags=accepted?requested:0;
    if(!PW_SYNC_PE_LINKED)pw_sync_flags&=~PW_SYNC_PE;
    pw_sync_configured=1;
    char value[16];snprintf(value,sizeof(value),"%u",pw_sync_flags);setenv("PW_CPU_SYNC_FLAGS",value,1);
#ifdef __ORBIS__
    extern int (*pw_wine_sync_defer_hook)(unsigned);
    __atomic_store_n(&pw_wine_sync_defer_hook,pw_sync_perf_defer,__ATOMIC_RELEASE);
#endif
    fprintf(stderr,"PWCPUSYNC version=1 control=%s present=%d parsed=%d accepted=%d requested=%u flags=%u atomic_lock=%u defer_signals=%u pe_fast_sync=%u pe_linked=%d dependencies=defer_requires_atomic,pe_requires_both\n",
        PW_SYNC_PERF_FILE,exists,parsed,accepted,requested,pw_sync_flags,!!(pw_sync_flags&1),!!(pw_sync_flags&2),!!(pw_sync_flags&4),PW_SYNC_PE_LINKED);
}
unsigned pw_sync_perf_flags(void) {return pw_sync_flags;}
static uint64_t pw_sync_cookie(void)
{
#ifdef __ORBIS__
    return (uint64_t)(uintptr_t)scePthreadSelf()<<2;
#else
    return (uint64_t)(uintptr_t)pthread_self()<<2;
#endif
}
static void pw_sync_atomic_enter(uint64_t cookie)
{
    if((__atomic_load_n(&pw_sync_guard,__ATOMIC_ACQUIRE)&~UINT64_C(3))==cookie)return;
    unsigned spins=0;
    for(;;) {
        uint64_t expected=0;
        if(__atomic_compare_exchange_n(&pw_sync_guard,&expected,cookie,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return;
        if(spins<1024) {__builtin_ia32_pause();spins++;}
        else if(spins<1040) {sched_yield();spins++;}
        else {
#ifdef __ORBIS__
            sceKernelUsleep(20);
#else
            struct timespec wait={0,20000};nanosleep(&wait,NULL);
#endif
        }
    }
}
int pw_sync_perf_defer(unsigned bits)
{
    if(pw_parallel_signal_defer(bits))return 1;
    if(!(pw_sync_flags&PW_SYNC_DEFER)||!(bits&3))return 0;
    uint64_t cookie=pw_sync_cookie(),owner=__atomic_load_n(&pw_sync_guard,__ATOMIC_ACQUIRE);
    while((owner&~UINT64_C(3))==cookie) {
        if(__atomic_compare_exchange_n(&pw_sync_guard,&owner,owner|(bits&3),0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return 1;
    }
    return 0;
}
static unsigned pw_sync_atomic_leave(void)
{
    return (unsigned)(__atomic_exchange_n(&pw_sync_guard,0,__ATOMIC_RELEASE)&3);
}
static void pw_sync_redeliver(unsigned bits)
{
    if(!bits)return;
#ifdef __ORBIS__
    extern void pw_wine_signal_redeliver(unsigned);
    pw_wine_signal_redeliver(bits);
#else
    if(bits&1)pthread_kill(pthread_self(),SIGQUIT);
    if(bits&2)pthread_kill(pthread_self(),SIGUSR1);
#endif
}
