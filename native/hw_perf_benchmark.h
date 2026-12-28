/* SPDX-License-Identifier: MIT */
#ifndef HW_PERF_BENCHMARK_H
#define HW_PERF_BENCHMARK_H
/* Opt-in boot controller: fresh-title A/B/A runs, with selectable suite/repeats.
 * An interrupted/failed stage aborts, restores the saved experiment file and
 * never loops on a crash. No request means no behavior change. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdint.h>
#ifndef PB_STATE_ROOT
#define PB_STATE_ROOT "/data/orbisdesk/perf-benchmark"
#define PB_RESULT_ROOT "/data/wine-prefix/drive_c/orbis/perf-benchmark"
#define PB_CONFIG "/data/orbisdesk/perf-experiments.txt"
#define PB_NEXT "/data/orbisdesk/next.txt"
#endif
#ifndef PB_NOTE
#define PB_NOTE(...) fprintf(stderr,__VA_ARGS__)
#endif
struct pb_campaign {char session[25];unsigned step,warmup_ms,measure_ms,original_present,suite,repeats;};
static const char *const pb_workloads[]={"submit","copy","update","upload","wait"};
static unsigned pb_stage_count(const struct pb_campaign *c) {return (c->suite?6u:15u)*c->repeats;}
static unsigned pb_case_index(const struct pb_campaign *c) {return c->suite?((c->step/3)%2?3u:1u):(c->step/3)%5;}
static const char *pb_suite_name(const struct pb_campaign *c) {return c->suite?"copy-onion":"all";}
static int pb_read(const char *path,char *data,size_t capacity)
{
#ifdef __ORBIS__
    int fd=sceKernelOpen(path,0,0);
#else
    int fd=open(path,O_RDONLY);
#endif
    if(fd<0){
#ifdef __ORBIS__
        return fd==(int)0x80020002?-1:-2;
#else
        return errno==ENOENT?-1:-2;
#endif
    }
    size_t used=0;int bad=0;
    while(used<capacity){
#ifdef __ORBIS__
        int64_t n=(int64_t)sceKernelRead(fd,data+used,capacity-used);
#else
        ssize_t n=read(fd,data+used,capacity-used);
#endif
        if(n<0||(uint64_t)n>capacity-used){bad=1;break;}if(!n)break;used+=(size_t)n;
    }
#ifdef __ORBIS__
    sceKernelClose(fd);
#else
    close(fd);
#endif
    if(bad||used==capacity)return -2;data[used]=0;return (int)used;
}
static int pb_remove(const char *path)
{
#ifdef __ORBIS__
    return sceKernelUnlink(path);
#else
    return unlink(path);
#endif
}
static int pb_rename(const char *from,const char *to)
{
#ifdef __ORBIS__
    return sceKernelRename(from,to);
#else
    return rename(from,to);
#endif
}
static int pb_write(const char *path,const char *data,size_t size)
{
    char temporary[320];if(snprintf(temporary,sizeof(temporary),"%s.tmp",path)>=(int)sizeof(temporary))return 0;
#ifdef __ORBIS__
    int fd=sceKernelOpen(temporary,0x601,0644); /* FreeBSD WRONLY|CREAT|TRUNC, not musl flag values. */
#else
    int fd=open(temporary,O_WRONLY|O_CREAT|O_TRUNC,0644);
#endif
    if(fd<0)return 0;
    size_t used=0;while(used<size){
#ifdef __ORBIS__
        int64_t n=(int64_t)sceKernelWrite(fd,data+used,size-used);
#else
        ssize_t n=write(fd,data+used,size-used);
#endif
        if(n<=0||(uint64_t)n>size-used)break;used+=(size_t)n;
    }
#ifdef __ORBIS__
    int rc=sceKernelFsync(fd);if(sceKernelClose(fd))rc=-1;
#else
    int rc=fsync(fd);if(close(fd))rc=-1;
#endif
    if(used!=size||rc||pb_rename(temporary,path)){pb_remove(temporary);return 0;}return 1;
}
static int pb_session_valid(const char *name)
{
    size_t n=strlen(name);if(n<1||n>24)return 0;
    for(size_t i=0;i<n;i++)if(!((name[i]>='a'&&name[i]<='z')||(name[i]>='0'&&name[i]<='9')||name[i]=='-'))return 0;
    return 1;
}
static int pb_uint(const char *s,unsigned *value)
{
    unsigned n=0;if(!*s)return 0;for(;*s;s++){if(*s<'0'||*s>'9'||n>100000)return 0;n=n*10+(unsigned)(*s-'0');}*value=n;return 1;
}
static int pb_parse(char *text,struct pb_campaign *c,int state)
{
    unsigned seen=0;memset(c,0,sizeof(*c));c->repeats=1;
    for(char *at=text;*at;){char *end=strchr(at,'\n');if(end)*end=0;char *eq=strchr(at,'=');if(!eq)return 0;*eq++=0;
        unsigned bit=0;
        if(!strcmp(at,"session")){bit=1;if(!pb_session_valid(eq))return 0;strcpy(c->session,eq);}
        else if(!strcmp(at,"warmup_ms")){bit=2;if(!pb_uint(eq,&c->warmup_ms)||c->warmup_ms<100||c->warmup_ms>30000)return 0;}
        else if(!strcmp(at,"measure_ms")){bit=4;if(!pb_uint(eq,&c->measure_ms)||c->measure_ms<100||c->measure_ms>60000)return 0;}
        else if(state&&!strcmp(at,"step")){bit=8;if(!pb_uint(eq,&c->step)||c->step>=75)return 0;}
        else if(state&&!strcmp(at,"original_present")){bit=16;if(!pb_uint(eq,&c->original_present)||c->original_present>1)return 0;}
        else if(!strcmp(at,"suite")){bit=32;if(!strcmp(eq,"all"))c->suite=0;else if(!strcmp(eq,"copy-onion"))c->suite=1;else return 0;}
        else if(!strcmp(at,"repeats")){bit=64;if(!pb_uint(eq,&c->repeats)||!c->repeats||c->repeats>5)return 0;}
        else return 0;
        if(seen&bit)return 0;seen|=bit;if(!end)break;at=end+1;
    }
    return (seen&~96u)==(state?31u:7u)&&c->step<pb_stage_count(c);
}
static unsigned pb_stage_flags(unsigned stage) {return stage%3==1?1u<<((stage/3)%5):0;}
static unsigned pb_campaign_flags(const struct pb_campaign *c) {return c->suite?(c->step%3==1?1u<<pb_case_index(c):0):pb_stage_flags(c->step);}
static int pb_control(const struct pb_campaign *c,char *out,size_t capacity)
{
    unsigned flags=pb_campaign_flags(c);
    int n=snprintf(out,capacity,"run=bench-%s-s%02u\ntrace=1\nlimit=off\nfg=0\nsubmit_batch=%u\ncopy_coalesce=%u\nstream_updates=%u\nupload_onion=%u\nwait_spin=%u\n",
        c->session,c->step,!!(flags&1),!!(flags&2),!!(flags&4),!!(flags&8),!!(flags&16));
    return n>0&&(size_t)n<capacity?n:0;
}
static int pb_save_state(const struct pb_campaign *c)
{
    char state[256];int n=snprintf(state,sizeof(state),"session=%s\nwarmup_ms=%u\nmeasure_ms=%u\nstep=%u\noriginal_present=%u\nsuite=%s\nrepeats=%u\n",c->session,c->warmup_ms,c->measure_ms,c->step,c->original_present,pb_suite_name(c),c->repeats);
    return pb_write(PB_STATE_ROOT "/active.txt",state,(size_t)n);
}
static int pb_restore(const struct pb_campaign *c,const char *why)
{
    char saved[4097],current[4097],owned[512],archive[320];
    int size=pb_read(PB_STATE_ROOT "/saved-config.txt",saved,sizeof(saved));
    int got=pb_read(PB_CONFIG,current,sizeof(current));int own_size=pb_control(c,owned,sizeof(owned));
    int already_original=c->original_present?(size>=0&&got==size&&!memcmp(saved,current,(size_t)size)):got==-1;
    int owns=got==own_size&&own_size>0&&!memcmp(current,owned,(size_t)got);
    if(!already_original&&!owns){PB_NOTE("PWBENCH restore=preserved_external_config session=%s\n",c->session);}
    else if(!already_original){
        if(size<0||(c->original_present?!pb_write(PB_CONFIG,saved,(size_t)size):pb_remove(PB_CONFIG)!=0))return 0;
    }
    snprintf(archive,sizeof(archive),PB_STATE_ROOT "/%s-%s.txt",c->session,why);
    if(pb_rename(PB_STATE_ROOT "/active.txt",archive))return 0;
    PB_NOTE("PWBENCH session=%s status=%s restored=%d\n",c->session,why,already_original||owns);return 1;
}
static int pb_done(const struct pb_campaign *c)
{
    char path[320],actual[256],expected[256];snprintf(path,sizeof(path),PB_RESULT_ROOT "/%s-s%02u.done",c->session,c->step);
    int n=pb_read(path,actual,sizeof(actual));if(n<0)return 0;
    int length=snprintf(expected,sizeof(expected),"session=%s\nstep=%u\nflags=%u\ncase=%s\nstatus=pass\n",c->session,c->step,pb_campaign_flags(c),pb_workloads[pb_case_index(c)]);
    /* Windows text files may use CRLF. Compare the complete normalized marker. */
    size_t out=0;for(int i=0;i<n;i++)if(actual[i]!='\r')actual[out++]=actual[i];actual[out]=0;
    return out==(size_t)length&&!memcmp(actual,expected,out);
}
static int pb_campaign_boot(void)
{
    char text[4097],pending[1024];struct pb_campaign c;int state=pb_read(PB_STATE_ROOT "/active.txt",text,sizeof(text));
    int fresh=state==-1;
    if(fresh){int request=pb_read(PB_STATE_ROOT "/request.txt",text,sizeof(text));if(request==-1)return 0;
        if(request<0||!pb_parse(text,&c,0)){PB_NOTE("PWBENCH rejected=invalid_request\n");pb_rename(PB_STATE_ROOT "/request.txt",PB_STATE_ROOT "/rejected-request.txt");return -1;}
        char archived[320];snprintf(archived,sizeof(archived),PB_STATE_ROOT "/%s-request.txt",c.session);
        char exists[1];if(pb_read(archived,exists,sizeof(exists))!=-1){PB_NOTE("PWBENCH rejected=session_reused\n");return -1;}
        if(pb_read(PB_NEXT,pending,sizeof(pending))!=-1){PB_NOTE("PWBENCH deferred=program_pending\n");return 0;}
        int size=pb_read(PB_CONFIG,text,sizeof(text));if(size< -1)return -1;c.original_present=size>=0;
        if(!pb_write(PB_STATE_ROOT "/saved-config.txt",text,size>=0?(size_t)size:0)||!pb_save_state(&c)||pb_rename(PB_STATE_ROOT "/request.txt",archived))return -1;
    }else{
        if(state<0||!pb_parse(text,&c,1)){PB_NOTE("PWBENCH error=invalid_active_state\n");return -1;}
        if(!pb_done(&c)){pb_restore(&c,"aborted");return -1;}
        if(c.step+1==pb_stage_count(&c)){return pb_restore(&c,"complete")?0:-1;}
        char current[512],owned[512];int expected=pb_control(&c,owned,sizeof(owned));
        int current_size=pb_read(PB_CONFIG,current,sizeof(current));
        if(current_size!=expected||expected<=0||memcmp(current,owned,(size_t)expected)){pb_restore(&c,"aborted");return -1;}
        /* The previous stage owns the file until the next write succeeds. */
        unsigned previous=c.step;c.step++;
        if(pb_read(PB_NEXT,pending,sizeof(pending))!=-1){c.step=previous;pb_restore(&c,"aborted");return -1;}
        char control[512];int length=pb_control(&c,control,sizeof(control));
        if(!length||!pb_write(PB_CONFIG,control,(size_t)length)){c.step=previous;pb_restore(&c,"aborted");return -1;}
        if(!pb_save_state(&c)){pb_restore(&c,"aborted");return -1;}
    }
    char control[512];int length=pb_control(&c,control,sizeof(control));
    if(!length||!pb_write(PB_CONFIG,control,(size_t)length)){pb_restore(&c,"aborted");return -1;}
    int n=snprintf(pending,sizeof(pending),"C:\\orbis\\perfbench64.exe\n--case\n%s\n--session\n%s\n--step\n%u\n--expected-flags\n%u\n--warmup-ms\n%u\n--measure-ms\n%u\n",pb_workloads[pb_case_index(&c)],c.session,c.step,pb_campaign_flags(&c),c.warmup_ms,c.measure_ms);
    if(n<=0||n>=(int)sizeof(pending)||!pb_write(PB_NEXT,pending,(size_t)n)){pb_restore(&c,"aborted");return -1;}
    PB_NOTE("PWBENCH session=%s step=%u/%u case=%s flags=%u warmup_ms=%u measure_ms=%u\n",c.session,c.step+1,pb_stage_count(&c),pb_workloads[pb_case_index(&c)],pb_campaign_flags(&c),c.warmup_ms,c.measure_ms);
    return 1;
}
#endif
