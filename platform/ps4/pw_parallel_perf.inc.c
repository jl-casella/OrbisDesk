/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* All readers are short, try-only host-FS operations. Complex operations retain
 * the original recursive lock, with exclusive access to this gate. No object
 * lifetime/queue/table mutation may bypass the exclusive side. */
#include "pw_parallel_perf.h"
#include "pw_perf_defaults.h"
#define PW_PAR_WRITER 0x80000000u
#define PW_PAR_STRIPES 64u
static unsigned pw_parallel_settings,pw_parallel_configured,pw_parallel_gate;
static int pw_parallel_trace;
static unsigned pw_parallel_stripes[PW_PAR_STRIPES];
static __thread unsigned pw_parallel_critical,pw_parallel_pending;
static int pw_parallel_signal_defer(unsigned bits)
{
    if(!(bits&3)||!__atomic_load_n(&pw_parallel_critical,__ATOMIC_ACQUIRE))return 0;
    __atomic_fetch_or(&pw_parallel_pending,bits&3,__ATOMIC_RELAXED);return 1;
}
static unsigned long long pw_parallel_hits,pw_parallel_misses;
static int pw_parallel_parse(const char *data,size_t size,unsigned *value)
{
    char text[192];unsigned seen=0,flags=0;
    if(!size||size>=sizeof(text)||memchr(data,0,size))return 0;
    memcpy(text,data,size);text[size]=0;
    for(char *p=text;*p;){char *line=p;while(*p&&*p!='\n'&&*p!='\r')p++;if(*p)*p++=0;if(!*line)continue;
        char *eq=strchr(line,'=');if(!eq)return 0;*eq++=0;if(strlen(eq)!=1||(*eq!='0'&&*eq!='1'))return 0;
        unsigned bit;
        if(!strcmp(line,"version")){bit=1;if(*eq!='1')return 0;}
        else if(!strcmp(line,"object_lanes")){bit=2;if(*eq=='1')flags|=PW_PARALLEL_OBJECTS;}
        else if(!strcmp(line,"cs_wake")){bit=4;if(*eq=='1')flags|=PW_PARALLEL_CS_WAKE;}
        else return 0;
        if(seen&bit)return 0;
        seen|=bit;
    }
    if(seen!=7)return 0;
    *value=flags;return 1;
}
void pw_parallel_configure(void)
{
    if(pw_parallel_configured)return;
    char data[192];size_t used=0;unsigned requested=PW_DEFAULT_PARALLEL_FLAGS;int present=0,failed=0;
#ifdef __ORBIS__
    int fd=sceKernelOpen(PW_PARALLEL_FILE,0,0);
    if(fd>=0){present=1;while(used<sizeof(data)){int64_t n=(int64_t)sceKernelRead(fd,data+used,sizeof(data)-used);if(n<0||(uint64_t)n>sizeof(data)-used){failed=1;break;}if(!n)break;used+=(size_t)n;}sceKernelClose(fd);}
    else if(fd!=(int32_t)0x80020002){present=1;failed=1;}
#else
    FILE *file=fopen(PW_PARALLEL_FILE,"rb");if(file){present=1;used=fread(data,1,sizeof(data),file);failed=ferror(file);fclose(file);}
    else if(errno!=ENOENT){present=1;failed=1;}
#endif
    int parsed=!present||(!failed&&pw_parallel_parse(data,used,&requested));
    int accepted=parsed&&(!(requested&PW_PARALLEL_OBJECTS)||(pw_sync_flags==3||pw_sync_flags==7));
    pw_parallel_settings=accepted?requested:0;pw_parallel_configured=1;
    const char *trace=getenv("ORBIS_PERF_TRACE");pw_parallel_trace=trace&&!strcmp(trace,"1");
    char value[16];snprintf(value,sizeof(value),"%u",pw_parallel_settings);setenv("PW_PARALLEL_FLAGS",value,1);
    fprintf(stderr,"PWPARALLEL version=1 present=%d parsed=%d accepted=%d requested=%u flags=%u object_lanes=%u cs_wake=%u cpu_flags=%u pe_lifetime_gate=exclusive_try\n",present,parsed,accepted,requested,pw_parallel_settings,!!(pw_parallel_settings&1),!!(pw_parallel_settings&2),pw_sync_flags);
}
unsigned pw_parallel_flags(void){return pw_parallel_settings;}
static void pw_parallel_writer_enter(void)
{
    if(!(pw_parallel_settings&PW_PARALLEL_OBJECTS))return;
    __atomic_fetch_or(&pw_parallel_gate,PW_PAR_WRITER,__ATOMIC_ACQ_REL);
    unsigned spins=0;
    while(__atomic_load_n(&pw_parallel_gate,__ATOMIC_ACQUIRE)!=PW_PAR_WRITER){
        /* Existing global owner protects suspend/quit while readers drain. */
        if(spins++<1024)__builtin_ia32_pause();
        else if(spins<1040)sched_yield();
        else {
#ifdef __ORBIS__
            sceKernelUsleep(20);
#else
            struct timespec wait={0,20000};nanosleep(&wait,NULL);
#endif
        }
    }
}
static void pw_parallel_writer_leave(void)
{
    if(pw_parallel_settings&PW_PARALLEL_OBJECTS)__atomic_store_n(&pw_parallel_gate,0,__ATOMIC_RELEASE);
}
static int pw_parallel_read_try(unsigned a,unsigned b,unsigned *first,unsigned *second)
{
    if(!(pw_parallel_settings&PW_PARALLEL_OBJECTS))return 0;
    __atomic_store_n(&pw_parallel_critical,1,__ATOMIC_RELEASE);
    unsigned value=__atomic_load_n(&pw_parallel_gate,__ATOMIC_RELAXED);
    *first=a%PW_PAR_STRIPES;*second=b%PW_PAR_STRIPES;
    if(*second<*first){unsigned swap=*first;*first=*second;*second=swap;}
    if((value&PW_PAR_WRITER)||value==PW_PAR_WRITER-1||!__atomic_compare_exchange_n(&pw_parallel_gate,&value,value+1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))goto fail;
    value=0;if(!__atomic_compare_exchange_n(&pw_parallel_stripes[*first],&value,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))goto gate_fail;
    if(*first!=*second){value=0;if(!__atomic_compare_exchange_n(&pw_parallel_stripes[*second],&value,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)){__atomic_store_n(&pw_parallel_stripes[*first],0,__ATOMIC_RELEASE);goto gate_fail;}}
    return 1;
gate_fail:
    __atomic_fetch_sub(&pw_parallel_gate,1,__ATOMIC_RELEASE);
fail:
    if(pw_parallel_trace)__atomic_add_fetch(&pw_parallel_misses,1,__ATOMIC_RELAXED);
    __atomic_store_n(&pw_parallel_critical,0,__ATOMIC_RELEASE);pw_sync_redeliver(__atomic_exchange_n(&pw_parallel_pending,0,__ATOMIC_ACQ_REL));return 0;
}
static void pw_parallel_read_leave(unsigned first,unsigned second,int handled)
{
    if(first!=second)__atomic_store_n(&pw_parallel_stripes[second],0,__ATOMIC_RELEASE);
    __atomic_store_n(&pw_parallel_stripes[first],0,__ATOMIC_RELEASE);
    __atomic_fetch_sub(&pw_parallel_gate,1,__ATOMIC_RELEASE);
    if(pw_parallel_trace)__atomic_add_fetch(handled?&pw_parallel_hits:&pw_parallel_misses,1,__ATOMIC_RELAXED);
    __atomic_store_n(&pw_parallel_critical,0,__ATOMIC_RELEASE);pw_sync_redeliver(__atomic_exchange_n(&pw_parallel_pending,0,__ATOMIC_ACQ_REL));
}
