/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Fixed work per sample. No logging, allocation or QPC inside an operation.
 * The watchdog fails the entire executable; it never writes a pass marker. */
#ifndef SYNCBENCH_CPU_H
#define SYNCBENCH_CPU_H
#include <stdint.h>
#include <errno.h>
#include <math.h>
#define CSB_BATCH 256
#define CSB_MAX_SAMPLES 131072
static const char *const csb_names[]={"manual_wait","event_cycle","set_reset","semaphore_cycle",
    "mutex_recursive","wait_any","wait_all","timeout_zero","finite_wait","alertable_wait",
    "previous_output","access_denied","semaphore_overflow","handle_reuse","mutex_contend2","mutex_contend4","mutex_contend6",
    "private_events2","private_events4","private_events6"};
#define CSB_CASES (sizeof(csb_names)/sizeof(csb_names[0]))
struct csb_sample {unsigned worker,index;double us;};
struct csb_worker {unsigned which,id;HANDLE event[2],mutex,start;volatile LONG *stop,*failed;
    struct csb_sample *samples;unsigned count;LARGE_INTEGER hz;};
typedef LONG (WINAPI *csb_nt_set)(HANDLE,LONG *);
static csb_nt_set csb_set;
static int csb_uint(const char *s,unsigned *out,unsigned max)
{char *end;errno=0;unsigned long n=strtoul(s,&end,10);if(!*s||*s<'0'||*s>'9'||*end||errno||n>max)return 0;*out=(unsigned)n;return 1;}
static int csb_id(const char *s)
{size_t n=strlen(s);if(!n||n>24)return 0;for(size_t i=0;i<n;i++)if(!((s[i]>='a'&&s[i]<='z')||(s[i]>='0'&&s[i]<='9')||s[i]=='-'))return 0;return 1;}
static DWORD WINAPI csb_watchdog(void *arg)
{if(WaitForSingleObject((HANDLE)arg,240000)!=WAIT_OBJECT_0)ExitProcess(124);return 0;}
static int csb_operation(struct csb_worker *w)
{
    DWORD r;LONG previous=-1;HANDLE temp;
    switch(w->which){
    case 0:return WaitForSingleObject(w->event[0],INFINITE)==WAIT_OBJECT_0;
    case 1:return SetEvent(w->event[0])&&WaitForSingleObject(w->event[0],INFINITE)==WAIT_OBJECT_0;
    case 2:return SetEvent(w->event[0])&&ResetEvent(w->event[0]);
    case 3:return ReleaseSemaphore(w->event[0],1,NULL)&&WaitForSingleObject(w->event[0],INFINITE)==WAIT_OBJECT_0;
    case 4:return WaitForSingleObject(w->mutex,INFINITE)==WAIT_OBJECT_0&&WaitForSingleObject(w->mutex,INFINITE)==WAIT_OBJECT_0&&ReleaseMutex(w->mutex)&&ReleaseMutex(w->mutex);
    case 5:return WaitForMultipleObjects(2,w->event,FALSE,INFINITE)==WAIT_OBJECT_0;
    case 6:return SetEvent(w->event[0])&&SetEvent(w->event[1])&&WaitForMultipleObjects(2,w->event,TRUE,INFINITE)==WAIT_OBJECT_0;
    case 7:return WaitForSingleObject(w->event[0],0)==WAIT_TIMEOUT;
    case 8:return WaitForSingleObject(w->event[0],1)==WAIT_OBJECT_0;
    case 9:return WaitForSingleObjectEx(w->event[0],INFINITE,TRUE)==WAIT_OBJECT_0;
    case 10:return csb_set(w->event[0],&previous)==0&&previous==1;
    case 11:SetLastError(0);return !SetEvent(w->event[1])&&GetLastError()==ERROR_ACCESS_DENIED;
    case 12:SetLastError(0);return !ReleaseSemaphore(w->event[0],1,NULL)&&GetLastError()==ERROR_TOO_MANY_POSTS;
    case 13:temp=CreateEventA(NULL,FALSE,TRUE,NULL);if(!temp)return 0;r=WaitForSingleObject(temp,INFINITE);return CloseHandle(temp)&&r==WAIT_OBJECT_0;
    default:
        if(w->which>=17)return SetEvent(w->event[0])&&WaitForSingleObject(w->event[0],INFINITE)==WAIT_OBJECT_0;
        if(WaitForSingleObject(w->mutex,INFINITE)!=WAIT_OBJECT_0)return 0;
        /* Protected shared count catches lost exclusion, not just return codes. */
        previous=*w->failed;*w->failed=previous+1;
        return ReleaseMutex(w->mutex)!=0;
    }
}
static DWORD WINAPI csb_worker_run(void *arg)
{
    struct csb_worker *w=arg;unsigned batch=0;LARGE_INTEGER a,b;
    if(WaitForSingleObject(w->start,10000)!=WAIT_OBJECT_0)return 2;
    while(!InterlockedCompareExchange(w->stop,0,0)){
        if(w->count==CSB_MAX_SAMPLES)return 3;
        QueryPerformanceCounter(&a);
        for(unsigned i=0;i<CSB_BATCH;i++)if(!csb_operation(w))return 4;
        QueryPerformanceCounter(&b);
        if(b.QuadPart<a.QuadPart)return 5;
        w->samples[w->count++]=(struct csb_sample){w->id,batch++,(b.QuadPart-a.QuadPart)*1e6/(double)w->hz.QuadPart};
    }
    return 0;
}
static int csb_setup(struct csb_worker *w,unsigned which)
{
    w->which=which;
    w->event[0]=which==3||which==12?CreateSemaphoreA(NULL,which==12?1:0,1,NULL):
        CreateEventA(NULL,which!=1&&which!=6&&which<17,which==0||which==5||which==8||which==9||which==10,NULL);
    w->event[1]=CreateEventA(NULL,which!=6,which==5,NULL);
    if(which==11){CloseHandle(w->event[1]);w->event[1]=NULL;
        if(!DuplicateHandle(GetCurrentProcess(),w->event[0],GetCurrentProcess(),&w->event[1],SYNCHRONIZE,FALSE,0))return 0;}
    w->mutex=CreateMutexA(NULL,FALSE,NULL);
    return w->event[0]&&w->event[1]&&w->mutex;
}
static DWORD WINAPI csb_abandon(void *arg)
{return WaitForSingleObject((HANDLE)arg,INFINITE)==WAIT_OBJECT_0?0:1;}
static int csb_correctness(void)
{
    HANDLE m=CreateMutexA(NULL,FALSE,NULL),t;DWORD code;int ok=0;
    if(!m)return 0;t=CreateThread(NULL,0,csb_abandon,m,0,NULL);if(!t){CloseHandle(m);return 0;}
    if(WaitForSingleObject(t,10000)==WAIT_OBJECT_0&&GetExitCodeThread(t,&code)&&!code&&WaitForSingleObject(m,1000)==WAIT_ABANDONED)ok=ReleaseMutex(m)!=0;
    CloseHandle(t);CloseHandle(m);return ok;
}
static int csb_case(FILE *csv,FILE *log,unsigned which,unsigned warmup,unsigned measure,LARGE_INTEGER hz)
{
    struct csb_worker w[6]={{0}};HANDLE threads[6]={0},start=CreateEventA(NULL,TRUE,FALSE,NULL);
    volatile LONG stop=0,count=0;unsigned n=which<14?1:(which-14)%3==0?2:(which-14)%3==1?4:6;int ok=start!=NULL;
    /* Warm-up uses separate workers and objects. Measured arrays start empty. */
    for(unsigned phase=0;phase<2&&ok;phase++){
        unsigned created=0;stop=0;count=0;ResetEvent(start);
        for(unsigned j=0;j<n;j++){
            memset(&w[j],0,sizeof(w[j]));w[j].id=j;w[j].hz=hz;w[j].start=start;w[j].stop=&stop;w[j].failed=&count;
            w[j].samples=calloc(CSB_MAX_SAMPLES,sizeof(*w[j].samples));
            if(!w[j].samples||!csb_setup(&w[j],which)){ok=0;break;}
            if(j&&which>=14&&which<17){CloseHandle(w[j].mutex);w[j].mutex=w[0].mutex;}
            threads[j]=CreateThread(NULL,0,csb_worker_run,&w[j],0,NULL);if(!threads[j]){ok=0;break;}created++;
        }
        LARGE_INTEGER a,b;QueryPerformanceCounter(&a);SetEvent(start);if(ok)Sleep(phase?measure:warmup);
        InterlockedExchange(&stop,1);
        if(created&&WaitForMultipleObjects(created,threads,TRUE,30000)!=WAIT_OBJECT_0)ExitProcess(125);
        QueryPerformanceCounter(&b);unsigned total=0;
        for(unsigned j=0;j<created;j++){DWORD code;if(!GetExitCodeThread(threads[j],&code)||code||!w[j].count)ok=0;total+=w[j].count;CloseHandle(threads[j]);}
        if(which>=14&&which<17&&count!=(LONG)(total*CSB_BATCH))ok=0;
        if(phase&&ok){
            for(unsigned j=0;j<n;j++)for(unsigned k=0;k<w[j].count;k++)
                if(fprintf(csv,"%s,%u,%u,%u,%.9f\n",csb_names[which],j,k,CSB_BATCH,w[j].samples[k].us)<0)ok=0;
            fprintf(log,"case=%s status=%s workers=%u samples=%u operations=%u elapsed_ms=%.6f\n",csb_names[which],ok?"pass":"fail",n,total,total*CSB_BATCH,(b.QuadPart-a.QuadPart)*1000.0/hz.QuadPart);fflush(log);
        }
        for(unsigned j=0;j<n;j++){if(w[j].event[0])CloseHandle(w[j].event[0]);if(w[j].event[1])CloseHandle(w[j].event[1]);if(w[j].mutex&&(j==0||which<14||which>=17))CloseHandle(w[j].mutex);free(w[j].samples);}
    }
    if(start)CloseHandle(start);return ok;
}
static FILE *csb_new(const char *path)
{HANDLE f=CreateFileA(path,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);if(f==INVALID_HANDLE_VALUE)return NULL;CloseHandle(f);return fopen(path,"wb");}
static int csb_main(int argc,char **argv)
{
    const char *session=NULL,*dir="C:\\orbis\\cpu-sync-benchmark";unsigned step=0,flags=99,warmup=250,measure=1000,reference=0;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--reference")){reference=1;continue;}
        if(i+1>=argc)return 2;const char *key=argv[i],*v=argv[++i];
        if(!strcmp(key,"--session")){if(!csb_id(v))return 2;session=v;}
        else if(!strcmp(key,"--step")){if(!csb_uint(v,&step,143))return 2;}
        else if(!strcmp(key,"--expected-flags")){if(!csb_uint(v,&flags,7))return 2;}
        else if(!strcmp(key,"--warmup-ms")){if(!csb_uint(v,&warmup,5000)||warmup<100)return 2;}
        else if(!strcmp(key,"--measure-ms")){if(!csb_uint(v,&measure,5000)||measure<100)return 2;}
        else if(!strcmp(key,"--output-dir")){if(!*v||strlen(v)>180)return 2;dir=v;}
        else return 2;
    }
    if(!session||(flags!=0&&flags!=1&&flags!=3&&flags!=7))return 2;
    char env[16]={0},run[96]={0};DWORD got=GetEnvironmentVariableA("PW_CPU_SYNC_FLAGS",env,sizeof(env));unsigned actual=99;
    if(!reference&&(!got||got>=sizeof(env)||!csb_uint(env,&actual,7)||actual!=flags||(flags==7&&sizeof(void*)!=4)))return 3;
    GetEnvironmentVariableA("ORBIS_PERF_RUN",run,sizeof(run));
    LARGE_INTEGER hz;if(!QueryPerformanceFrequency(&hz)||hz.QuadPart<=0)return 3;
    FARPROC address=GetProcAddress(GetModuleHandleA("ntdll.dll"),"NtSetEvent");
    _Static_assert(sizeof(address)==sizeof(csb_set),"Windows function pointer ABI");memcpy(&csb_set,&address,sizeof(csb_set));if(!csb_set)return 3;
    CreateDirectoryA(dir,NULL);char base[MAX_PATH],path[MAX_PATH];snprintf(base,sizeof(base),"%s\\%s-s%02u",dir,session,step);
    snprintf(path,sizeof(path),"%s.log",base);FILE *log=csb_new(path);if(!log)return 3;
    snprintf(path,sizeof(path),"%s.csv",base);FILE *csv=csb_new(path);if(!csv){fclose(log);return 3;}
    fprintf(log,"PWCPUBENCH schema=1 session=%s step=%u flags=%u actual=%u arch=%u reference=%u run=%s warmup_ms=%u measure_ms=%u qpf=%lld\n",session,step,flags,actual,(unsigned)(sizeof(void*)*8),reference,run[0]?run:"unrecorded",warmup,measure,hz.QuadPart);fflush(log);
    fputs("case,worker,sample,operations,batch_us\n",csv);
    HANDLE done=CreateEventA(NULL,TRUE,FALSE,NULL),watch=done?CreateThread(NULL,0,csb_watchdog,done,0,NULL):NULL;
    int ok=watch&&csb_correctness();fprintf(log,"correctness_abandon=%s\n",ok?"pass":"fail");
    for(unsigned i=0;i<CSB_CASES&&ok;i++)ok=csb_case(csv,log,i,warmup,measure,hz);
    if(ferror(csv)||fclose(csv))ok=0;fprintf(log,"status=%s\n",ok?"pass":"fail");if(fclose(log))ok=0;
    if(ok){snprintf(path,sizeof(path),"%s.done",base);FILE *f=csb_new(path);if(!f)ok=0;else{fprintf(f,"session=%s\nstep=%u\nflags=%u\nreference=%u\nstatus=pass\n",session,step,flags,reference);if(fclose(f))ok=0;}}
    if(done)SetEvent(done);if(watch){WaitForSingleObject(watch,5000);CloseHandle(watch);}if(done)CloseHandle(done);return ok?0:1;
}
#endif
