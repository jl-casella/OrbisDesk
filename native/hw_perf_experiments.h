/* SPDX-License-Identifier: MIT */
#ifndef HW_PERF_EXPERIMENTS_H
#define HW_PERF_EXPERIMENTS_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#ifdef __ORBIS__
#include <sys/types.h>
/* The helper declares other kernel ABIs locally. Do not import the full SDK header there. */
#ifndef _SCE_KERNEL_H_
extern int32_t sceKernelOpen(const char *,int32_t,mode_t);
extern size_t sceKernelRead(int32_t,void *,size_t);
extern int32_t sceKernelClose(int32_t);
#endif
extern uint64_t sceKernelGetTscFrequency(void);
#endif
#include "../platform/ps4/pw_perf_experiments.h"
#include "../platform/ps4/pw_perf_defaults.h"
#ifndef HW_PERF_EXPERIMENTS_FILE
#define HW_PERF_EXPERIMENTS_FILE "/data/orbisdesk/perf-experiments.txt"
#endif
struct hw_perf_experiments {
    unsigned flags;
    int active, trace, limit, fg;
    char run[49];
    int vk_batch_run; /* 32-bit winevulkan (tools/wine_vk_batch_run.py); not a graphics backend flag */
    int vk_batch_stage; /* the same, tools/wine_vk_batch_stage.py */
    int thread_prio; /* platform/ps4/pw_wine_threads.c; not a graphics backend flag */
};
/* Strict, transactional configuration: malformed/duplicate/unknown rows reject the whole file.
 * No shell expansion, paths, cache deletion or changes to persistent overlay preferences. */
struct hw_perf_reader {FILE *file;const char *data;size_t size,position;};
static int hw_perf_get(struct hw_perf_reader *r)
{
    return r->file?fgetc(r->file):r->position<r->size?(unsigned char)r->data[r->position++]:EOF;
}
static int hw_perf_line(struct hw_perf_reader *r,char *line,size_t capacity)
{
    size_t n=0;int ch;
    while((ch=hw_perf_get(r))!=EOF) {
        if(ch=='\n'||ch=='\r') {line[n]=0;return 1;}
        if(!ch||n+1>=capacity)return -1;
        line[n++]=(char)ch;
    }
    line[n]=0;return n?1:0;
}
static int hw_perf_experiments_parse_reader(struct hw_perf_reader *reader, struct hw_perf_experiments *out)
{
    static const char *const names[]={"submit_batch","copy_coalesce","stream_updates","upload_onion","wait_spin","pipe_switch","raster_8rb","fast_qpc","trace","limit","fg","run","vk_batch_run","vk_batch_stage","thread_prio"};
    struct hw_perf_experiments c={PW_DEFAULT_GPU_FLAGS,1,PW_DEFAULT_PERF_TRACE,-1,-1,"product",PW_DEFAULT_VK_BATCH_RUN,PW_DEFAULT_VK_BATCH_STAGE,0};
    unsigned seen=0;
    char line[256];
    int status;
    while((status=hw_perf_line(reader,line,sizeof(line)))>0) {
        if(!line[0]||line[0]=='#') continue;
        char *eq=strchr(line,'=');
        if(!eq) return 0;
        *eq++=0;
        unsigned k;
        for(k=0;k<sizeof(names)/sizeof(names[0]);k++) if(!strcmp(line,names[k])) break;
        if(k==sizeof(names)/sizeof(names[0])||(seen&(1u<<k))) return 0;
        seen|=1u<<k;
        if(k<9) {
            if(strcmp(eq,"0")&&strcmp(eq,"1")) return 0;
            if(k<8) {if(eq[0]=='1') c.flags|=1u<<k;else c.flags&=~(1u<<k);}
            else c.trace=eq[0]=='1';
        } else if(k==9) {
            if(!strcmp(eq,"keep")) c.limit=-1;
            else if(!strcmp(eq,"off")) c.limit=0;
            else if(!strcmp(eq,"30")) c.limit=30;
            else if(!strcmp(eq,"60")) c.limit=60;
            else return 0;
        } else if(k==10) {
            if(!strcmp(eq,"keep")) c.fg=-1;
            else if(!strcmp(eq,"0")||!strcmp(eq,"1")) c.fg=eq[0]-'0';
            else return 0;
        } else if(k==12) {
            if(strcmp(eq,"0")&&strcmp(eq,"1")) return 0;
            c.vk_batch_run=eq[0]=='1';
        } else if(k==13) {
            if(strcmp(eq,"0")&&strcmp(eq,"1")) return 0;
            c.vk_batch_stage=eq[0]=='1';
        } else if(k==14) {
            if(strcmp(eq,"0")&&strcmp(eq,"1")) return 0;
            c.thread_prio=eq[0]=='1';
        } else {
            if(!*eq||strlen(eq)>=sizeof(c.run)) return 0;
            for(const char *p=eq;*p;p++) if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-')) return 0;
            strcpy(c.run,eq);
        }
    }
    if(status<0||(reader->file&&ferror(reader->file))) return 0;
    *out=c;
    return 1;
}
static int hw_perf_experiments_parse(FILE *file,struct hw_perf_experiments *out)
{
    struct hw_perf_reader reader={file,NULL,0,0};
    return hw_perf_experiments_parse_reader(&reader,out);
}
static struct hw_perf_experiments hw_perf_experiments_load(void)
{
    struct hw_perf_experiments c={PW_DEFAULT_GPU_FLAGS,1,PW_DEFAULT_PERF_TRACE,-1,-1,"product",PW_DEFAULT_VK_BATCH_RUN,PW_DEFAULT_VK_BATCH_STAGE,0};
#ifdef __ORBIS__
    /* Root-title libc opens can fail for a file the kernel can read (same policy as trace.txt). */
    int fd=sceKernelOpen(HW_PERF_EXPERIMENTS_FILE,0,0);
    if(fd>=0) {
        char data[4097];size_t used=0;int failed=0;
        while(used<sizeof(data)) {
            int64_t n=(int64_t)sceKernelRead(fd,data+used,sizeof(data)-used);
            if(n<0||(uint64_t)n>sizeof(data)-used) {failed=1;break;}
            if(!n)break;
            used+=(size_t)n;
        }
        sceKernelClose(fd);
        struct hw_perf_reader reader={NULL,data,used,0};
        if(failed||used==sizeof(data)||!hw_perf_experiments_parse_reader(&reader,&c)) {
            c=(struct hw_perf_experiments){0,0,0,-1,-1,"rejected",0,0,0};
            fprintf(stderr,"PWEXPERIMENT rejected=invalid_kernel_file flags=0\n");
        }
        return c;
    }
#endif
    FILE *file=fopen(HW_PERF_EXPERIMENTS_FILE,"r");
    if(file) {
        if(!hw_perf_experiments_parse(file,&c)) {c=(struct hw_perf_experiments){0,0,0,-1,-1,"rejected",0,0,0};fprintf(stderr,"PWEXPERIMENT rejected=invalid_file flags=0\n");}
        fclose(file);
    } else if(errno!=ENOENT) {c=(struct hw_perf_experiments){0,0,0,-1,-1,"rejected",0,0,0};fprintf(stderr,"PWEXPERIMENT rejected=open_failed errno=%d flags=0\n",errno);}
    return c;
}
static void hw_perf_setenv(const char *name,const char *value)
{
    if(setenv(name,value,1)) {fprintf(stderr,"PWEXPERIMENT rejected=environment_failed name=%s errno=%d\n",name,errno);abort();}
}
static void hw_perf_experiments_export(const struct hw_perf_experiments *c)
{
    char word[24];
    snprintf(word,sizeof(word),"%u",c->flags);hw_perf_setenv("ORBIS_PERF_FLAGS",word);
    hw_perf_setenv("ORBIS_PERF_TRACE",c->active&&c->trace?"1":"0");
    snprintf(word,sizeof(word),"%d",c->limit);hw_perf_setenv("ORBIS_PERF_LIMIT",word);
    snprintf(word,sizeof(word),"%d",c->fg);hw_perf_setenv("ORBIS_PERF_FG",word);
    hw_perf_setenv("ORBIS_PERF_RUN",c->run);
    hw_perf_setenv("PW_VK_BATCH_RUN",c->active&&c->vk_batch_run?"1":"0");
    hw_perf_setenv("PW_VK_BATCH_STAGE",c->active&&c->vk_batch_stage?"1":"0");
#ifdef __ORBIS__
    /* read by the 64-bit ntdll.dll (platform/ps4/pw_qpc64.inc.c); 0 keeps Wine's clock */
    snprintf(word,sizeof(word),"%llu",(unsigned long long)(c->flags&PW_EXP_FAST_QPC?sceKernelGetTscFrequency():0));
    hw_perf_setenv("PW_FAST_QPC_HZ",word);
#endif
    fprintf(stderr,"PWEXPERIMENT version=1 active=%d run=%s flags=%u submit_batch=%d copy_coalesce=%d stream_updates=%d upload_onion=%d wait_spin=%d pipe_switch=%d raster_8rb=%d fast_qpc=%d trace=%d limit=%d fg=%d vk_batch_run=%d vk_batch_stage=%d restart=required\n",
        c->active,c->run,c->flags,!!(c->flags&1),!!(c->flags&2),!!(c->flags&4),!!(c->flags&8),!!(c->flags&16),!!(c->flags&32),!!(c->flags&64),!!(c->flags&128),c->active&&c->trace,c->limit,c->fg,c->active&&c->vk_batch_run,c->active&&c->vk_batch_stage);
}
#endif
