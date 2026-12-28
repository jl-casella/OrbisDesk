/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* OrbisDesk W195: the in-process server reaches one thread with a signal (SIGUSR1: suspend,
 * thread context). The console has no tkill or thr_kill2 (W064), but libkernel's pthread_kill
 * signals one thread of this process. The server knows a thread by its kernel id
 * (pthread_getthreadid_np, ntdll's get_unix_tid), so this table maps that id to its pthread_t,
 * as prospero-win's wine/ps5/pw_wine_threads.c (LGPL-2.1+) does. Threads enter the table from
 * pthread_create (linked with --wrap=pthread_create, tools/build-wine-hardware.py) and the main
 * thread from a constructor; a thread leaves it from its key destructor, before it exits. */
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <stdatomic.h>
#include "pw_thread_quiesce.h"
#include "pw_thread_priority.h"

enum {PW_WINE_THREADS_MAX=1024};
typedef struct Entry {long tid;pthread_t thread;uint64_t token;_Atomic int *quiet;_Atomic unsigned *busy;struct pw_prio_thread prio;} Entry;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static Entry entries[PW_WINE_THREADS_MAX];
static unsigned count;
static pthread_key_t leave_key;
static pthread_once_t key_once=PTHREAD_ONCE_INIT;
static unsigned full_reported,kill_reported,fail_reported;
static uint64_t next_token;
static _Atomic int registry_reliable=1;
static int key_ready;
static _Thread_local _Atomic int this_quiet;

extern int pthread_getthreadid_np(void);       /* libkernel; the SDK has no pthread_np.h */
extern int pw_wine_orbis_signal(int signal);  /* pw_wine_signals.c: SDK (musl) number to the kernel's */
extern int pw_wine_pthread_sigmask(int,const sigset_t *,sigset_t *);

/* A quit handler exits the target pthread. It must not interrupt that thread
 * while it owns the registry mutex, or its leave destructor would deadlock.
 * 05.24 (The Lost Forest's Mono GC, "PWSERVER stuck ... req=29" select; Age of
 * Empires II closed by the overlay, "req=8" terminate_thread): nor a suspend.
 * SIGUSR1's handler waits in the server until the thread is resumed; taken
 * while this mutex was held, the server's next send_thread_signal waited for
 * the mutex in pw_wine_thread_kill and the whole title froze. Both signals
 * arrive once the mutex is released. */
static int thread_lock(sigset_t *previous)
{
    sigset_t set;sigemptyset(&set);sigaddset(&set,SIGQUIT);sigaddset(&set,SIGUSR1);
    if(pw_wine_pthread_sigmask(SIG_BLOCK,&set,previous)) {registry_reliable=0;return -1;}
    if(pthread_mutex_lock(&lock)) {
        registry_reliable=0;pw_wine_pthread_sigmask(SIG_SETMASK,previous,NULL);return -1;
    }
    return 0;
}
static void thread_unlock(const sigset_t *previous)
{
    pthread_mutex_unlock(&lock);
    if(pw_wine_pthread_sigmask(SIG_SETMASK,previous,NULL))registry_reliable=0;
}

static Entry *find_locked(long tid)
{
    for(unsigned i=0;i<count;i++) if(entries[i].tid==tid) return &entries[i];
    return NULL;
}
static void prio_balance(void);  /* lock held */
static void prio_unlock(const sigset_t *previous);
static void prio_leave(Entry *entry);
static void leave(void *value)
{
    long tid=(long)(intptr_t)value;
    sigset_t previous;if(thread_lock(&previous))return;
    Entry *entry=find_locked(tid);
    if(entry) {
        const int balance=entry->prio.rank||entry->prio.bound;
        if(balance)prio_leave(entry);
        *entry=entries[--count];
        if(balance)prio_balance();  /* its place goes to another thread */
    }
    prio_unlock(&previous);
}
static void make_key(void)
{
    if(pthread_key_create(&leave_key,leave)) {registry_reliable=0;fprintf(stderr,"PWTHREAD key_create failed\n");}
    else key_ready=1;
}
static void enter(void)
{
    long tid=pthread_getthreadid_np();
    int full=0;
    pthread_once(&key_once,make_key);
    if(!key_ready)return;
    sigset_t previous;if(thread_lock(&previous))return;
    Entry *entry=find_locked(tid);
    if(entry) entry->thread=pthread_self();
    else if(count<PW_WINE_THREADS_MAX) {
        if(!++next_token) registry_reliable=0;
        atomic_store(&this_quiet,0);
        entries[count++]=(Entry){tid,pthread_self(),next_token,&this_quiet,NULL,{0}};
    }
    else {full=1;registry_reliable=0;}
    thread_unlock(&previous);
    if(full) {
        if(full_reported++<8) fprintf(stderr,"PWTHREAD table_full tid=%ld count=%u\n",tid,count);
        return;
    }
    if(pthread_setspecific(leave_key,(void *)(intptr_t)tid)) {
        registry_reliable=0;
        if(!thread_lock(&previous)) {
            Entry *entry=find_locked(tid);if(entry)*entry=entries[--count];
            thread_unlock(&previous);
        }
    }
}
__attribute__((constructor)) static void enter_main(void) {enter();}

/* Called only after Wine has closed its thread channels, immediately before
 * pthread_exit. No PE/guest code or DLL detach runs after this boundary.
 * Lock-free: SIGQUIT may have interrupted code using the registry mutex. */
void pw_wine_thread_quiescent(void) {atomic_store_explicit(&this_quiet,1,memory_order_release);}

/* 0: past the native Wine exit boundary, 1: still active, 2: unknown.
 * Tokens distinguish native thread-id reuse. Never infer quiet from a Wine
 * server handle becoming signalled; the pthread may still be running. */
unsigned pw_wine_thread_query(int pid,long tid,uint64_t *token)
{
    unsigned active=2;
    if(pid!=getpid()||tid<=0)return active;
    sigset_t previous;if(thread_lock(&previous))return active;
    Entry *entry=find_locked(tid);
    if(registry_reliable) {
        if(*token && (!entry||entry->token!=*token))active=0;
        else if(entry) {
            *token=entry->token;
            active=atomic_load_explicit(entry->quiet,memory_order_acquire)?0:1;
        }else active=0;
    }
    thread_unlock(&previous);
    return active;
}

/* Windows thread priorities (perf-experiments.txt thread_prio=1; the rules are in pw_thread_priority.h). Off, no
 * thread's priority is read or set here. scePthreadSetprio takes 256 (first) to 767 (last). */
extern int scePthreadSetprio(pthread_t thread,int priority);
extern int scePthreadGetprio(pthread_t thread,int *priority);
extern void scePthreadGetaffinity(pthread_t thread,uint64_t *mask);  /* the SDK declares it void */
static _Atomic int prio_on;
static int prio_server,prio_fault;       /* under the lock */
static unsigned prio_reported;
/* what to log once the lock is free: a suspended thread can own stderr's lock (as 05.24's freeze above) */
typedef struct PrioNote {const char *failed;long tid;int base,now,was;} PrioNote;
static PrioNote prio_notes[8];
static unsigned prio_note_count;

static void prio_note(PrioNote note)  /* lock held */
{
    if(prio_note_count<sizeof(prio_notes)/sizeof(prio_notes[0])&&prio_reported<64) {
        prio_reported++;prio_notes[prio_note_count++]=note;
    }
}
static void prio_unlock(const sigset_t *previous)
{
    PrioNote notes[sizeof(prio_notes)/sizeof(prio_notes[0])];
    const unsigned n=prio_note_count;
    for(unsigned i=0;i<n;i++)notes[i]=prio_notes[i];
    prio_note_count=0;
    thread_unlock(previous);
    for(unsigned i=0;i<n;i++)
        if(notes[i].failed)fprintf(stderr,"PWPRIO off step=%s tid=%ld rc=%#x\n",notes[i].failed,notes[i].tid,(unsigned)notes[i].now);
        else fprintf(stderr,"PWPRIO tid=%ld windows=%d level=%d was=%d\n",notes[i].tid,notes[i].base,notes[i].now,notes[i].was);
}
static void prio_failed(const char *step,long tid,int rc)  /* lock held */
{
    if(!prio_fault)prio_note((PrioNote){step,tid,0,rc,0});
    prio_fault=1;
}
/* The calling thread is about to end and leave the table: back to normal before another takes its place. Lock held. */
static void prio_leave(Entry *entry)
{
    if(!entry->prio.level||entry->prio.level==PW_PRIO_NORMAL)return;
    const int rc=scePthreadSetprio(entry->thread,PW_PRIO_NORMAL);
    if(rc)prio_failed("leave",entry->tid,rc);
}
/* Puts every table thread at the priority the rules give it now. Lock held. After a failure all go back to normal. */
static void prio_balance(void)
{
    if(!atomic_load_explicit(&prio_on,memory_order_acquire))return;
    for(int pass=0;pass<2;pass++) {
        struct pw_prio_pick pick={{0}};
        const int allowed=prio_server&&!prio_fault&&registry_reliable,failed_before=prio_fault;
        if(allowed)for(unsigned i=0;i<count;i++)pw_prio_consider(&pick,&entries[i].prio,entries[i].token);
        /* lowered first: never more than PW_PRIO_RAISED threads above normal, not even for a moment */
        for(int raise=0;raise<2;raise++)for(unsigned i=0;i<count;i++) {
            Entry *entry=&entries[i];
            const int old=entry->prio.level?entry->prio.level:PW_PRIO_NORMAL;
            const int now=prio_fault?PW_PRIO_NORMAL:pw_prio_level(&pick,&entry->prio,entry->token);
            if(now==old||(now<old)!=raise)continue;
            const int rc=scePthreadSetprio(entry->thread,now);
            if(rc) {prio_failed("set",entry->tid,rc);if(raise)break;continue;}
            entry->prio.level=now;
            prio_note((PrioNote){NULL,entry->tid,entry->prio.base,now,old});
        }
        if(prio_fault==failed_before)break;  /* a failure in this pass: once more, back to normal */
    }
}
/* The launcher, on the title's main thread, before Wine starts. Refused (off, logged) unless the title runs at the
 * console's normal priority on enough cores. */
int pw_wine_thread_priority_configure(int enabled)
{
    int level=0,rc=0;
    uint64_t cores=0;
    if(!enabled)return 0;
    rc=scePthreadGetprio(pthread_self(),&level);
    scePthreadGetaffinity(pthread_self(),&cores);
    cores&=0xff;
    const int on=!rc&&level==PW_PRIO_NORMAL&&__builtin_popcountll(cores)>=PW_PRIO_CORES;
    fprintf(stderr,"PWPRIO configured on=%d rc=%#x main=%d cores=%llx normal=%d high=%d critical=%d service=%d raised_max=%d\n",
            on,(unsigned)rc,level,(unsigned long long)cores,PW_PRIO_NORMAL,PW_PRIO_HIGH,PW_PRIO_CRITICAL,PW_PRIO_SERVICE,
            PW_PRIO_RAISED);
    atomic_store_explicit(&prio_on,on,memory_order_release);
    return on;
}
/* A calling thread that every program depends on (PW_PRIO_SERVER, or another service) goes above all the programs'
 * threads. No program's thread is raised before the server's own is, nor after a service's failed. */
void pw_wine_thread_service(int kind)
{
    if(!atomic_load_explicit(&prio_on,memory_order_acquire))return;
    const long tid=pthread_getthreadid_np();
    sigset_t previous;if(thread_lock(&previous))return;
    Entry *entry=find_locked(tid);
    if(!entry)prio_failed("service",tid,kind);
    else entry->prio.service=1;
    prio_balance();
    if(entry&&!prio_fault&&kind==PW_PRIO_SERVER)prio_server=1;
    prio_balance();
    const int failed=prio_fault;
    prio_unlock(&previous);
    fprintf(stderr,"PWPRIO service=%d tid=%ld failed=%d\n",kind,tid,failed);
}
/* apply_thread_priority (server/thread.c, tools/wine_thread_priority.py): the thread's Windows priority relative to its
 * process, -15 to 15. A thread of another process (pop_wine_child) is not ours to set. */
void pw_wine_thread_priority(int pid,long tid,int base)
{
    if(!atomic_load_explicit(&prio_on,memory_order_acquire)||pid!=getpid())return;
    sigset_t previous;if(thread_lock(&previous))return;
    Entry *entry=find_locked(tid);
    if(entry) {
        const int rank=pw_prio_rank(base),changed=rank!=entry->prio.rank;
        entry->prio.base=base;entry->prio.rank=rank;
        if(changed)prio_balance();
    }
    prio_unlock(&previous);
}
/* A new thread may take its creator's priority: it starts at normal, whoever made it. */
static void prio_thread_start(void)
{
    if(!atomic_load_explicit(&prio_on,memory_order_acquire))return;
    const int rc=scePthreadSetprio(pthread_self(),PW_PRIO_NORMAL);
    if(!rc)return;
    sigset_t previous;if(thread_lock(&previous))return;
    prio_failed("start",pthread_getthreadid_np(),rc);prio_balance();
    prio_unlock(&previous);
}

typedef struct Start {void *(*routine)(void *);void *arg;} Start;
static void *start(void *value)
{
    Start start=*(Start *)value;free(value);
    prio_thread_start();
    enter();
    return start.routine(start.arg);
}
int __real_pthread_create(pthread_t *thread,const pthread_attr_t *attr,void *(*routine)(void *),void *arg);
int __wrap_pthread_create(pthread_t *thread,const pthread_attr_t *attr,void *(*routine)(void *),void *arg)
{
    Start *value=malloc(sizeof(*value));
    if(!value) return EAGAIN;
    value->routine=routine;value->arg=arg;
    int status=__real_pthread_create(thread,attr,start,value);
    if(status) free(value);
    return status;
}

/* send_thread_signal (server/ptrace.c, tools/build-wine-delete-server.py). The call is made
 * with the table locked: a thread leaves the table before it exits, so a pthread_t found here
 * is a live thread's. Fails with ESRCH for a thread that is not (or no longer) in the table. */
int pw_wine_thread_kill(int pid,long tid,int signal)
{
    int orbis=pw_wine_orbis_signal(signal),status;
    if(pid!=getpid()) {errno=ESRCH;return -1;}
    if(!orbis) {errno=EINVAL;return -1;}
    sigset_t previous;if(thread_lock(&previous)) {errno=ENOSYS;return -1;}
    Entry *entry=find_locked(tid);
    status=!registry_reliable?ENOSYS:entry?pthread_kill(entry->thread,orbis):ESRCH;
    thread_unlock(&previous);
    if(status?fail_reported++<64:kill_reported++<16)
        fprintf(stderr,"PWTHREAD kill tid=%ld sig=%d/%d status=%d\n",tid,signal,orbis,status);
    if(status) {errno=status;return -1;}
    return 0;
}

/* 05.17 (GTA IV hitches while driving; 05.16's stallprobe64.exe suspended threads through Wine, read no context for
 * 96% of its samples and froze the game): the stall sampler (platform/ps4/pw_stall_sample.c) signals only threads that
 * run outside a timed Nt call. The operation trace (pw_optrace.inc.c) marks each Wine thread busy from the start to the
 * end of its outer Nt call; the first mark records where this thread's mark lives, so the sampler reads it under the
 * table lock, as pw_wine_thread_kill signals. A thread that never made a traced Nt call (a native one) is never
 * signalled. */
static _Thread_local _Atomic unsigned this_busy;
static _Thread_local int this_busy_known;
extern void pw_stall_sample_thread_seen(void) __attribute__((weak));
void pw_wine_thread_busy(unsigned busy)
{
    atomic_store_explicit(&this_busy,busy,memory_order_relaxed);
    if(this_busy_known)return;
    this_busy_known=1;
    long tid=pthread_getthreadid_np();
    sigset_t previous;if(thread_lock(&previous))return;
    Entry *entry=find_locked(tid);if(entry)entry->busy=&this_busy;
    thread_unlock(&previous);
    if(pw_stall_sample_thread_seen)pw_stall_sample_thread_seen();
}
/* Sends `signal` (SDK number) to every marked thread outside its Nt call but `self`; *waiting counts those inside. */
unsigned pw_wine_threads_signal_running(int signal,long self,unsigned *waiting)
{
    int orbis=pw_wine_orbis_signal(signal);
    unsigned sent=0,inside=0;
    if(!orbis)return 0;
    sigset_t previous;if(thread_lock(&previous))return 0;
    if(registry_reliable)for(unsigned i=0;i<count;i++) {
        Entry *entry=&entries[i];
        if(!entry->busy||entry->tid==self||atomic_load_explicit(entry->quiet,memory_order_acquire))continue;
        if(atomic_load_explicit(entry->busy,memory_order_relaxed)) {inside++;continue;}
        if(!pthread_kill(entry->thread,orbis))sent++;
    }
    thread_unlock(&previous);
    if(waiting)*waiting=inside;
    return sent;
}

/* OrbisDesk W278 (W276: NFS Underground 2's threads were to stay on one core, and every request failed with
 * ENOSYS: the SDK's sched_setaffinity is Linux's): set_thread_affinity (server/thread.c,
 * tools/build-wine-delete-server.py) sets one thread's cores through libkernel. A Windows mask's bit i is core i,
 * within the cores this title may use (captured from the first caller, before any thread is narrowed); a mask
 * with none of them fails with EINVAL. */
extern int scePthreadSetaffinity(pthread_t thread,uint64_t mask);

int pw_wine_thread_setaffinity(long tid,unsigned long long mask)
{
    static uint64_t title_cores;
    static unsigned set_reported,set_failed;
    uint64_t cores;
    int rc;
    if(!title_cores) {
        uint64_t current=0;
        scePthreadGetaffinity(pthread_self(),&current);
        title_cores=current&0xff?current&0xff:0x3f;
    }
    cores=mask&title_cores;
    if(!cores) {errno=EINVAL;return -1;}
    sigset_t previous;if(thread_lock(&previous)) {errno=ENOSYS;return -1;}
    Entry *entry=find_locked(tid);
    /* thread_prio: a thread about to be kept on few cores could wait behind a raised one, so those go back first */
    const int bound=__builtin_popcountll(cores)<PW_PRIO_CORES;
    const int was_bound=entry&&entry->prio.bound;
    if(entry&&bound&&!was_bound) {entry->prio.bound=1;prio_balance();}
    rc=entry?scePthreadSetaffinity(entry->thread,cores):-1;
    if(entry&&entry->prio.bound&&(rc?!was_bound:!bound)) {entry->prio.bound=0;prio_balance();}
    prio_unlock(&previous);
    if(rc?set_failed++<32:(cores!=title_cores&&set_reported++<64))
        fprintf(stderr,"PWTHREAD affinity tid=%ld mask=%llx cores=%llx of %llx rc=%#x found=%d\n",tid,mask,
                (unsigned long long)cores,(unsigned long long)title_cores,(unsigned)rc,entry!=NULL);
    if(!entry) {errno=ESRCH;return -1;}
    if(rc) {errno=EPERM;return -1;}
    return 0;
}
