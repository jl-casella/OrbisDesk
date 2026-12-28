#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""thread_prio (perf-experiments.txt): the real thread table and rules (platform/ps4/pw_wine_threads.c,
pw_thread_priority.h) with modeled scePthread calls, and the server's hook (tools/wine_thread_priority.py).

Does not claim anything about the console's scheduler.
"""
import pathlib,re,subprocess,sys,tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools'))
import wine_thread_priority as hook

N=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <sched.h>
#include <string.h>
#include <sys/syscall.h>
#define __ORBIS__ 1
'''+(ROOT/'platform/ps4/pw_wine_threads.c').read_text()+r'''
int pthread_getthreadid_np(void){return syscall(SYS_gettid);}
int pw_wine_orbis_signal(int sig){return sig;}
int pw_wine_pthread_sigmask(int how,const sigset_t *set,sigset_t *old){return pthread_sigmask(how,set,old);}
int __real_pthread_create(pthread_t *t,const pthread_attr_t *a,void *(*r)(void *),void *p){return pthread_create(t,a,r,p);}
int scePthreadSetaffinity(pthread_t t,uint64_t m){(void)t;(void)m;return 0;}
static uint64_t cores=63;
void scePthreadGetaffinity(pthread_t t,uint64_t *m){(void)t;*m=cores;}
/* the console's side: each thread's priority, the calls, and the most program threads above normal at any moment */
enum {THREADS=16};
static pthread_mutex_t model=PTHREAD_MUTEX_INITIALIZER;
static struct {pthread_t thread;int level,program;} seen[64];
static int seen_count,sets,gets,fail_level,main_level=700,most_raised;
static int *level_of(pthread_t t)
{
    for(int i=0;i<seen_count;i++)if(pthread_equal(seen[i].thread,t))return &seen[i].level;
    seen[seen_count].thread=t;seen[seen_count].level=700;return &seen[seen_count++].level;
}
int scePthreadSetprio(pthread_t t,int p)
{
    pthread_mutex_lock(&model);sets++;
    int rc=fail_level==p?(int)0x80020001:0;
    if(!rc) {
        *level_of(t)=p;
        int raised=0;
        for(int i=0;i<seen_count;i++) {assert(seen[i].level<=700&&seen[i].level>=670);raised+=seen[i].level<700&&seen[i].level>670;}
        if(raised>most_raised)most_raised=raised;
    }
    pthread_mutex_unlock(&model);return rc;
}
int scePthreadGetprio(pthread_t t,int *p){(void)t;gets++;*p=main_level;return 0;}

typedef struct Worker {pthread_t thread;_Atomic long tid;_Atomic int stop;int service;} Worker;
static void *work(void *value)
{
    Worker *w=value;
    if(w->service)pw_wine_thread_service(w->service);
    atomic_store(&w->tid,pthread_getthreadid_np());
    while(!atomic_load(&w->stop))usleep(200);
    return NULL;
}
static Worker *spawn(int service)
{
    Worker *w=calloc(1,sizeof(*w));w->service=service;
    assert(!__wrap_pthread_create(&w->thread,NULL,work,w));
    while(!atomic_load(&w->tid))usleep(100);
    return w;
}
static void finish(Worker *w){atomic_store(&w->stop,1);pthread_join(w->thread,NULL);
    pthread_mutex_lock(&model);for(int i=0;i<seen_count;i++)if(pthread_equal(seen[i].thread,w->thread)){assert(seen[i].level==700||w->service);seen[i]=seen[--seen_count];break;}pthread_mutex_unlock(&model);free(w);}
static int level(Worker *w){pthread_mutex_lock(&model);int l=*level_of(w->thread);pthread_mutex_unlock(&model);return l;}
static void windows(Worker *w,int base){pw_wine_thread_priority(getpid(),w->tid,base);}

static void test_rules(void)
{
    static const struct {int base,rank;} map[]={{-15,0},{-7,0},{-2,0},{-1,0},{0,0},{1,1},{2,1},{6,1},{15,2}};
    for(unsigned i=0;i<sizeof(map)/sizeof(*map);i++)assert(pw_prio_rank(map[i].base)==map[i].rank);
    assert(650<PW_PRIO_SERVICE&&PW_PRIO_SERVICE<PW_PRIO_CRITICAL&&PW_PRIO_CRITICAL<PW_PRIO_HIGH&&PW_PRIO_HIGH<PW_PRIO_NORMAL);
    assert(PW_PRIO_RAISED<PW_PRIO_CORES);
}
int main(int argc,char **argv)
{
    const char *mode=argc>1?argv[1]:"";
    test_rules();
    if(!strcmp(mode,"off")) {          /* off: not one priority call */
        assert(!pw_wine_thread_priority_configure(0));
        Worker *server=spawn(PW_PRIO_SERVER),*a=spawn(0);
        windows(a,15);windows(a,-15);assert(!pw_wine_thread_setaffinity(a->tid,1));assert(!pw_wine_thread_setaffinity(a->tid,63));
        finish(a);finish(server);assert(!sets&&!gets);return 0;
    }
    if(!strcmp(mode,"refused")) {      /* an unexpected main priority, or too few cores */
        main_level=690;assert(!pw_wine_thread_priority_configure(1));
        main_level=700;cores=7;assert(!pw_wine_thread_priority_configure(1));
        Worker *a=spawn(0);windows(a,15);finish(a);assert(!sets);return 0;
    }
    assert(pw_wine_thread_priority_configure(1));
    if(!strcmp(mode,"server-fails")) { /* the server could not go first: no program goes above normal */
        fail_level=PW_PRIO_SERVICE;
        Worker *server=spawn(PW_PRIO_SERVER),*a=spawn(0);windows(a,15);
        assert(level(server)==700&&level(a)==700&&most_raised==0);finish(a);finish(server);return 0;
    }
    if(!strcmp(mode,"service-fails")) { /* a later service failed: the raised threads go back */
        Worker *server=spawn(PW_PRIO_SERVER),*a=spawn(0);windows(a,15);assert(level(a)==PW_PRIO_CRITICAL);
        fail_level=PW_PRIO_SERVICE;Worker *audio=spawn(PW_PRIO_AUDIO);
        assert(level(a)==700&&level(server)==700&&level(audio)==700);
        windows(a,0);windows(a,15);assert(level(a)==700);finish(a);finish(audio);finish(server);return 0;
    }
    Worker *early=spawn(0);windows(early,15);assert(level(early)==700);  /* not before the server */
    Worker *server=spawn(PW_PRIO_SERVER);assert(level(server)==PW_PRIO_SERVICE);
    assert(level(early)==PW_PRIO_CRITICAL);
    Worker *a=spawn(0),*b=spawn(0),*c=spawn(0);
    windows(a,-15);windows(b,-2);assert(level(a)==700&&level(b)==700);   /* never below normal */
    windows(a,2);assert(level(a)==PW_PRIO_HIGH);
    windows(b,1);assert(level(b)==700);                                  /* two at most; the older one keeps it */
    windows(c,15);assert(level(c)==PW_PRIO_CRITICAL&&level(a)==700);     /* time-critical first */
    windows(c,0);assert(level(c)==700&&level(a)==PW_PRIO_HIGH);
    windows(server,15);assert(level(server)==PW_PRIO_SERVICE);
    pw_wine_thread_priority(getpid()+1,b->tid,15);assert(level(b)==700); /* another process's thread */
    finish(early);assert(level(a)==PW_PRIO_HIGH&&level(b)==PW_PRIO_HIGH);/* its place goes to the next */
    assert(!pw_wine_thread_setaffinity(c->tid,63));assert(level(a)==PW_PRIO_HIGH);
    assert(!pw_wine_thread_setaffinity(c->tid,1));                       /* a thread kept on one core: nobody raised */
    assert(level(a)==700&&level(b)==700&&level(server)==PW_PRIO_SERVICE);
    assert(!pw_wine_thread_setaffinity(c->tid,15));assert(level(a)==PW_PRIO_HIGH&&level(b)==PW_PRIO_HIGH);
    assert(!pw_wine_thread_setaffinity(c->tid,3));finish(c);assert(level(a)==PW_PRIO_HIGH); /* and until it ends */
    /* threads that come, ask for anything and go: never more than two raised, all back at the end */
    unsigned seed=1;Worker *many[THREADS]={0};
    for(int i=0;i<3000;i++) {
        int k=rand_r(&seed)%THREADS;
        if(!many[k])many[k]=spawn(0);
        else if(rand_r(&seed)%8==0) {finish(many[k]);many[k]=NULL;}
        else if(rand_r(&seed)%8==0)assert(!pw_wine_thread_setaffinity(many[k]->tid,rand_r(&seed)%2?63:1));
        else {static const int bases[]={-15,-2,-1,0,1,2,15};windows(many[k],bases[rand_r(&seed)%7]);}
    }
    for(int k=0;k<THREADS;k++)if(many[k])finish(many[k]);
    finish(a);finish(b);
    assert(most_raised==PW_PRIO_RAISED);
    int raised=0;for(int i=0;i<seen_count;i++)raised+=seen[i].level<700&&seen[i].level>PW_PRIO_SERVICE;
    assert(!raised&&level(server)==PW_PRIO_SERVICE);
    finish(server);return 0;
}
'''

def main():
    source=hook.OLD+'#endif\n'
    patched=hook.server_thread(source)
    assert '#ifdef __ORBIS__' in patched and 'thread->base_priority' in patched
    for bad in (patched,source+source):
        try:hook.server_thread(bad)
        except ValueError:pass
        else:raise AssertionError('unexpected server source accepted')
    pinned=ROOT/'.deps/wine/source/server/thread.c'
    if pinned.is_file():hook.server_thread(pinned.read_text());print('PASS: pinned server/thread.c')
    else:print('SKIP: pinned Wine source not here')
    # the literals the server and the driver pass are the header's
    kinds=dict(re.findall(r'(PW_PRIO_(?:SERVER|AUDIO))=(\d)',(ROOT/'platform/ps4/pw_thread_priority.h').read_text()))
    assert 'pw_wine_thread_service( %s /* PW_PRIO_SERVER'%kinds['PW_PRIO_SERVER'] in (ROOT/'tools/build-wine-delete-server.py').read_text()
    assert '__attribute__((weak)) void pw_wine_thread_service(int kind) {' in (ROOT/'native/wine_boot_services.c').read_text()
    assert 'pw_wine_thread_service(%s /* PW_PRIO_AUDIO'%kinds['PW_PRIO_AUDIO'] in (ROOT/'tools/build-audio-ps4.py').read_text()
    with tempfile.TemporaryDirectory() as tmp:
        src=pathlib.Path(tmp)/'t.c';src.write_text(N)
        for name,flags in (('address',['-fsanitize=address,undefined']),('thread',['-fsanitize=thread'])):
            exe=pathlib.Path(tmp)/name
            subprocess.run(['cc','-std=gnu11','-O1','-g','-Wall','-Werror','-Wno-unused-function',*flags,'-I'+str(ROOT/'platform/ps4'),
                            str(src),'-o',str(exe),'-lpthread'],check=True)
            for mode in ('off','refused','server-fails','service-fails','on'):
                out=subprocess.run(['setarch','-R',str(exe),mode],capture_output=True,text=True,timeout=60)
                if out.returncode:raise SystemExit('%s %s failed: %s\n%s'%(name,mode,out.returncode,out.stderr[-3000:]))
            print('PASS: %s, five modes'%name)

if __name__=='__main__':main()
